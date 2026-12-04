#include "parser.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef struct ImportState {
    char** paths;
    int count;
} ImportState;

typedef struct Parser {
    VM* vm;
    TokenArray* tokens;
    int current;
    bool had_error;
    bool panic;
    char base_dir[1024];
    ImportState* imports;
} Parser;

static Token* current_token(Parser* p) { return &p->tokens->tokens[p->current]; }
static Token* previous_token(Parser* p) { return &p->tokens->tokens[p->current - 1]; }
static bool check(Parser* p, TokenType type) { return current_token(p)->type == type; }
static bool at_end(Parser* p) { return check(p, TOK_EOF); }

static Token* advance(Parser* p) {
    if (!at_end(p)) p->current++;
    return previous_token(p);
}

static bool match(Parser* p, TokenType type) {
    if (!check(p, type)) return false;
    advance(p);
    return true;
}

static void error_at(Parser* p, Token* token, const char* message) {
    if (p->panic) return;
    p->panic = true;
    p->had_error = true;
    if (token->type == TOK_EOF) {
        fprintf(stderr, "[line %d] Parse error at end of file: %s\n", token->line, message);
    } else {
        fprintf(stderr, "[line %d] Parse error at '%.*s': %s\n",
                token->line, token->length, token->start, message);
    }
}

static void error_here(Parser* p, const char* message) {
    error_at(p, current_token(p), message);
}

static Token* consume(Parser* p, TokenType type, const char* message) {
    if (check(p, type)) return advance(p);
    error_here(p, message);
    return current_token(p);
}

static void skip_newlines(Parser* p) {
    while (match(p, TOK_NEWLINE)) {}
}

static void synchronize(Parser* p) {
    p->panic = false;
    while (!at_end(p)) {
        if (previous_token(p)->type == TOK_NEWLINE) return;
        if (check(p, TOK_NEWLINE)) { advance(p); return; }
        if (check(p, TOK_DEDENT)) return;
        advance(p);
    }
}

static Node* node(NodeType type, int line) { return isk_node_new(type, line); }

static Node* make_named_var(Parser* p, const char* name, int line) {
    Node* n = node(N_VAR, line);
    n->as.var.name = isk_string_new(p->vm, name, (int)strlen(name));
    return n;
}

static ObjString* token_string(Parser* p, Token* token) {
    return isk_string_new(p->vm, token->start, token->length);
}

static void append_node(Node*** array, int* count, Node* value) {
    *array = (Node**)realloc(*array, sizeof(Node*) * (size_t)(*count + 1));
    (*array)[(*count)++] = value;
}

/* ---------------- modules ---------------- */

static Node* parse_program(Parser* p);

static void dir_of(const char* path, char* out, size_t size) {
    if (size == 0) return;
    size_t len = strlen(path);
    size_t cut = 0;
    bool found = false;
    for (size_t i = len; i > 0; i--) {
        if (path[i - 1] == '/' || path[i - 1] == '\\') { cut = i - 1; found = true; break; }
    }
    if (!found) { snprintf(out, size, "."); return; }
    if (cut == 0) { snprintf(out, size, "%c", path[0]); return; }
    if (cut >= size) cut = size - 1;
    memcpy(out, path, cut);
    out[cut] = '\0';
}

static bool is_absolute_path(const char* p) {
    if (!p || !p[0]) return false;
    if (p[0] == '/' || p[0] == '\\') return true;
    return p[1] == ':';
}

static void join_path(char* out, size_t size, const char* base, const char* rel) {
    if (is_absolute_path(rel)) snprintf(out, size, "%s", rel);
    else snprintf(out, size, "%s/%s", base, rel);
}

static bool module_exists(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

static char* read_module_file(const char* path, int* out_len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0) { fclose(f); return NULL; }
    char* data = (char*)malloc((size_t)size + 1);
    if (!data) { fclose(f); return NULL; }
    size_t got = fread(data, 1, (size_t)size, f);
    fclose(f);
    data[got] = '\0';
    if (out_len) *out_len = (int)got;
    return data;
}

static bool import_seen(ImportState* state, const char* path) {
    if (!state) return false;
    for (int i = 0; i < state->count; i++)
        if (!strcmp(state->paths[i], path)) return true;
    return false;
}

static void import_add(ImportState* state, const char* path) {
    if (!state) return;
    state->paths = (char**)realloc(state->paths, sizeof(char*) * (size_t)(state->count + 1));
    size_t len = strlen(path);
    char* copy = (char*)malloc(len + 1);
    memcpy(copy, path, len + 1);
    state->paths[state->count++] = copy;
}

static Node* parse_import(Parser* p) {
    int line = previous_token(p)->line;
    Node* n = node(N_IMPORT, line);
    char spec[1024];
    spec[0] = '\0';

    if (match(p, TOK_STRING)) {
        ObjString* s = ISK_AS_STRING(previous_token(p)->literal);
        size_t len = (size_t)s->length;
        if (len >= sizeof(spec)) len = sizeof(spec) - 1;
        memcpy(spec, s->chars, len);
        spec[len] = '\0';
    } else if (match(p, TOK_NAME)) {
        Token* t = previous_token(p);
        size_t len = (size_t)t->length;
        if (len >= sizeof(spec)) len = sizeof(spec) - 1;
        memcpy(spec, t->start, len);
        spec[len] = '\0';
        while (match(p, TOK_DOT)) {
            Token part = *consume(p, TOK_NAME, "expected module name after '.'");
            size_t cur = strlen(spec);
            if (cur + 1 + (size_t)part.length >= sizeof(spec)) break;
            spec[cur] = '/';
            memcpy(spec + cur + 1, part.start, (size_t)part.length);
            spec[cur + 1 + (size_t)part.length] = '\0';
        }
    } else {
        error_here(p, "expected a module name or string after 'import'");
        return n;
    }

    size_t slen = strlen(spec);
    bool has_dot = false;
    for (size_t i = slen; i > 0; i--) {
        char c = spec[i - 1];
        if (c == '/' || c == '\\') break;
        if (c == '.') { has_dot = true; break; }
    }
    if (!has_dot && slen + 4 < sizeof(spec)) strcat(spec, ".isk");

    char path[2048];
    join_path(path, sizeof(path), p->base_dir, spec);
    if (!module_exists(path)) {
        char rel[1100];
        snprintf(rel, sizeof(rel), "modules/%s", spec);
        char alt[2048];
        join_path(alt, sizeof(alt), p->base_dir, rel);
        if (module_exists(alt)) snprintf(path, sizeof(path), "%s", alt);
    }
    if (!module_exists(path)) {
        char msg[2300];
        snprintf(msg, sizeof(msg), "cannot import '%s' (looked for %s)", spec, path);
        error_here(p, msg);
        return n;
    }
    if (import_seen(p->imports, path)) return n;
    import_add(p->imports, path);

    int length = 0;
    char* source = read_module_file(path, &length);
    (void)length;
    if (!source) {
        error_here(p, "cannot read imported module");
        return n;
    }
    TokenArray tokens;
    if (!isk_tokenize(p->vm, source, &tokens)) {
        free(source);
        p->had_error = true;
        return n;
    }
    Parser sub;
    memset(&sub, 0, sizeof(sub));
    sub.vm = p->vm;
    sub.tokens = &tokens;
    sub.imports = p->imports;
    dir_of(path, sub.base_dir, sizeof(sub.base_dir));
    Node* program = parse_program(&sub);
    isk_tokens_free(&tokens);
    free(source);
    if (sub.had_error) p->had_error = true;

    n->as.import.stmts = program->as.block.stmts;
    n->as.import.count = program->as.block.count;
    program->as.block.stmts = NULL;
    program->as.block.count = 0;
    isk_node_free(program);
    return n;
}

static Node* parse_expression(Parser* p);
static Node* parse_assignment(Parser* p);
static Node* parse_statement(Parser* p);
static Node* parse_suite(Parser* p);
static Node* parse_program(Parser* p);

static Node* parse_fstring(Parser* p, Token* token) {
    ObjString* raw = ISK_AS_STRING(token->literal);
    Node* result = node(N_FSTRING, token->line);
    Node** parts = NULL;
    bool* is_expr = NULL;
    int count = 0;
    StringBuilder literal;
    isk_sb_init(&literal);

    for (int i = 0; i < raw->length; i++) {
        char c = raw->chars[i];
        if (c == '{') {
            if (i + 1 < raw->length && raw->chars[i + 1] == '{') {
                isk_sb_append_char(&literal, '{');
                i++;
                continue;
            }
            if (literal.len > 0) {
                int len;
                char* text = isk_sb_take(&literal, &len);
                Node* part = node(N_STRING, token->line);
                part->as.literal.value = ISK_OBJ(isk_string_take(p->vm, text, len));
                append_node(&parts, &count, part);
                bool* grown = (bool*)realloc(is_expr, sizeof(bool) * (size_t)count);
                if (!grown) { fprintf(stderr, "iskra: out of memory\n"); exit(70); }
                is_expr = grown;
                is_expr[count - 1] = false;
                isk_sb_init(&literal);
            }
            int j = i + 1;
            int depth = 1;
            while (j < raw->length && depth > 0) {
                if (raw->chars[j] == '{') depth++;
                else if (raw->chars[j] == '}') depth--;
                if (depth > 0) j++;
            }
            if (depth != 0) {
                error_at(p, token, "unterminated expression in f-string");
                isk_sb_free(&literal);
                result->as.fstring.parts = parts;
                result->as.fstring.is_expr = is_expr;
                result->as.fstring.count = count;
                return result;
            }
            int inner_start = i + 1;
            int inner_len = j - inner_start;
            while (inner_len > 0 && (raw->chars[inner_start] == ' ' || raw->chars[inner_start] == '\t')) {
                inner_start++;
                inner_len--;
            }
            while (inner_len > 0 && (raw->chars[inner_start + inner_len - 1] == ' ' ||
                                     raw->chars[inner_start + inner_len - 1] == '\t')) inner_len--;
            if (inner_len == 0) {
                error_at(p, token, "empty expression in f-string");
                isk_sb_free(&literal);
                result->as.fstring.parts = parts;
                result->as.fstring.is_expr = is_expr;
                result->as.fstring.count = count;
                return result;
            }
            char* wrapped = (char*)malloc((size_t)inner_len + 3);
            wrapped[0] = '(';
            memcpy(wrapped + 1, raw->chars + inner_start, (size_t)inner_len);
            wrapped[inner_len + 1] = ')';
            wrapped[inner_len + 2] = '\0';
            TokenArray sub_tokens;
            isk_tokenize(p->vm, wrapped, &sub_tokens);
            Parser sub;
            sub.vm = p->vm;
            sub.tokens = &sub_tokens;
            sub.current = 0;
            sub.had_error = false;
            sub.panic = false;
            skip_newlines(&sub);
            Node* expr = parse_expression(&sub);
            if (sub.had_error) p->had_error = true;
            skip_newlines(&sub);
            if (!check(&sub, TOK_EOF)) error_at(&sub, current_token(&sub), "unexpected token in f-string");
            isk_tokens_free(&sub_tokens);
            free(wrapped);
            append_node(&parts, &count, expr);
            bool* grown = (bool*)realloc(is_expr, sizeof(bool) * (size_t)count);
            if (!grown) { fprintf(stderr, "iskra: out of memory\n"); exit(70); }
            is_expr = grown;
            is_expr[count - 1] = true;
            i = j;
        } else if (c == '}') {
            if (i + 1 < raw->length && raw->chars[i + 1] == '}') {
                isk_sb_append_char(&literal, '}');
                i++;
            } else {
                error_at(p, token, "unmatched '}' in f-string");
            }
        } else {
            isk_sb_append_char(&literal, c);
        }
    }
    if (literal.len > 0 || count == 0) {
        int len;
        char* text = isk_sb_take(&literal, &len);
        Node* part = node(N_STRING, token->line);
        part->as.literal.value = ISK_OBJ(isk_string_take(p->vm, text, len));
        append_node(&parts, &count, part);
        bool* grown = (bool*)realloc(is_expr, sizeof(bool) * (size_t)count);
        if (!grown) { fprintf(stderr, "iskra: out of memory\n"); exit(70); }
        is_expr = grown;
        is_expr[count - 1] = false;
    } else {
        isk_sb_free(&literal);
    }
    result->as.fstring.parts = parts;
    result->as.fstring.is_expr = is_expr;
    result->as.fstring.count = count;
    return result;
}

static Node* parse_primary(Parser* p) {
    if (match(p, TOK_INT)) {
        Node* n = node(N_INT, previous_token(p)->line);
        n->as.literal.value = previous_token(p)->literal;
        return n;
    }
    if (match(p, TOK_FLOAT)) {
        Node* n = node(N_FLOAT, previous_token(p)->line);
        n->as.literal.value = previous_token(p)->literal;
        return n;
    }
    if (match(p, TOK_STRING)) {
        Node* n = node(N_STRING, previous_token(p)->line);
        n->as.literal.value = previous_token(p)->literal;
        return n;
    }
    if (match(p, TOK_FSTRING)) return parse_fstring(p, previous_token(p));
    if (match(p, TOK_TRUE)) {
        Node* n = node(N_BOOL, previous_token(p)->line);
        n->as.literal.value = ISK_BOOL(true);
        return n;
    }
    if (match(p, TOK_FALSE)) {
        Node* n = node(N_BOOL, previous_token(p)->line);
        n->as.literal.value = ISK_BOOL(false);
        return n;
    }
    if (match(p, TOK_NIL)) {
        Node* n = node(N_NIL, previous_token(p)->line);
        n->as.literal.value = ISK_NIL;
        return n;
    }
    if (match(p, TOK_NAME)) {
        Node* n = node(N_VAR, previous_token(p)->line);
        n->as.var.name = token_string(p, previous_token(p));
        return n;
    }
    if (match(p, TOK_LPAREN)) {
        Node* expr = parse_expression(p);
        consume(p, TOK_RPAREN, "expected ')' after expression");
        return expr;
    }
    if (match(p, TOK_LBRACKET)) {
        Node* n = node(N_LIST, previous_token(p)->line);
        Node** items = NULL;
        int count = 0;
        if (!check(p, TOK_RBRACKET)) {
            do {
                append_node(&items, &count, parse_expression(p));
            } while (match(p, TOK_COMMA) && !check(p, TOK_RBRACKET));
        }
        consume(p, TOK_RBRACKET, "expected ']' after list");
        n->as.list.items = items;
        n->as.list.count = count;
        return n;
    }
    if (match(p, TOK_LBRACE)) {
        Node* n = node(N_MAP, previous_token(p)->line);
        Node** keys = NULL;
        Node** values = NULL;
        int count = 0;
        if (!check(p, TOK_RBRACE)) {
            do {
                Node* key = parse_expression(p);
                consume(p, TOK_COLON, "expected ':' in map literal");
                Node* value = parse_expression(p);
                keys = (Node**)realloc(keys, sizeof(Node*) * (size_t)(count + 1));
                values = (Node**)realloc(values, sizeof(Node*) * (size_t)(count + 1));
                keys[count] = key;
                values[count] = value;
                count++;
            } while (match(p, TOK_COMMA) && !check(p, TOK_RBRACE));
        }
        consume(p, TOK_RBRACE, "expected '}' after map");
        n->as.map.keys = keys;
        n->as.map.values = values;
        n->as.map.count = count;
        return n;
    }
    error_here(p, "expected expression");
    if (!at_end(p)) advance(p);
    return node(N_NIL, current_token(p)->line);
}

static Node* parse_postfix(Parser* p) {
    Node* expr = parse_primary(p);
    for (;;) {
        if (match(p, TOK_LPAREN)) {
            Node* n = node(N_CALL, previous_token(p)->line);
            Node** args = NULL;
            int count = 0;
            if (!check(p, TOK_RPAREN)) {
                do {
                    append_node(&args, &count, parse_expression(p));
                } while (match(p, TOK_COMMA) && !check(p, TOK_RPAREN));
            }
            consume(p, TOK_RPAREN, "expected ')' after arguments");
            n->as.call.callee = expr;
            n->as.call.args = args;
            n->as.call.argc = count;
            expr = n;
        } else if (match(p, TOK_LBRACKET)) {
            int line = previous_token(p)->line;
            Node* first = NULL;
            if (!check(p, TOK_COLON)) first = parse_expression(p);
            if (match(p, TOK_COLON)) {
                /* obj[start:stop] desugars to slice(obj, start, stop) */
                Node* start = first;
                Node* stop = NULL;
                if (!check(p, TOK_RBRACKET)) stop = parse_expression(p);
                consume(p, TOK_RBRACKET, "expected ']' after slice");
                Node* call = node(N_CALL, line);
                call->as.call.callee = make_named_var(p, "slice", line);
                Node** args = NULL;
                int argc = 0;
                append_node(&args, &argc, expr);
                append_node(&args, &argc, start ? start : node(N_NIL, line));
                append_node(&args, &argc, stop ? stop : node(N_NIL, line));
                call->as.call.args = args;
                call->as.call.argc = argc;
                expr = call;
            } else {
                consume(p, TOK_RBRACKET, "expected ']' after index");
                Node* n = node(N_INDEX, line);
                n->as.index.object = expr;
                n->as.index.index = first;
                expr = n;
            }
        } else if (match(p, TOK_DOT)) {
            Token name = *consume(p, TOK_NAME, "expected name after '.'");
            Node* n = node(N_ATTR, name.line);
            n->as.attr.object = expr;
            n->as.attr.name = token_string(p, &name);
            expr = n;
        } else {
            break;
        }
    }
    return expr;
}

static Node* parse_unary(Parser* p) {
    if (match(p, TOK_MINUS) || match(p, TOK_PLUS) || match(p, TOK_TILDE)) {
        Token* op = previous_token(p);
        Node* n = node(N_UNARY, op->line);
        n->as.unary.op = op->type;
        n->as.unary.operand = parse_unary(p);
        return n;
    }
    return parse_postfix(p);
}

static Node* parse_power(Parser* p) {
    Node* left = parse_unary(p);
    if (match(p, TOK_STAR_STAR)) {
        Token* op = previous_token(p);
        Node* n = node(N_BINARY, op->line);
        n->as.binary.left = left;
        n->as.binary.op = op->type;
        n->as.binary.right = parse_unary(p);
        return n;
    }
    return left;
}

static Node* binary_loop(Parser* p, Node* (*next)(Parser*), const TokenType* ops, int op_count) {
    Node* left = next(p);
    for (;;) {
        bool matched = false;
        for (int i = 0; i < op_count; i++) {
            if (check(p, ops[i])) {
                Token* op = advance(p);
                Node* n = node(N_BINARY, op->line);
                n->as.binary.left = left;
                n->as.binary.op = op->type;
                n->as.binary.right = next(p);
                left = n;
                matched = true;
                break;
            }
        }
        if (!matched) break;
    }
    return left;
}

static Node* parse_factor(Parser* p);
static Node* parse_term(Parser* p);
static Node* parse_shift(Parser* p);
static Node* parse_bit_and(Parser* p);
static Node* parse_bit_xor(Parser* p);
static Node* parse_bit_or(Parser* p);
static Node* parse_comparison(Parser* p);
static Node* parse_not(Parser* p);
static Node* parse_and(Parser* p);
static Node* parse_or(Parser* p);

static Node* parse_factor(Parser* p) {
    static const TokenType ops[] = {TOK_STAR, TOK_SLASH, TOK_SLASH_SLASH, TOK_PERCENT};
    return binary_loop(p, parse_power, ops, 4);
}

static Node* parse_term(Parser* p) {
    static const TokenType ops[] = {TOK_PLUS, TOK_MINUS};
    return binary_loop(p, parse_factor, ops, 2);
}

static Node* parse_shift(Parser* p) {
    static const TokenType ops[] = {TOK_LT_LT, TOK_GT_GT};
    return binary_loop(p, parse_term, ops, 2);
}

static Node* parse_bit_and(Parser* p) {
    static const TokenType ops[] = {TOK_AMP};
    return binary_loop(p, parse_shift, ops, 1);
}

static Node* parse_bit_xor(Parser* p) {
    static const TokenType ops[] = {TOK_CARET};
    return binary_loop(p, parse_bit_and, ops, 1);
}

static Node* parse_bit_or(Parser* p) {
    static const TokenType ops[] = {TOK_PIPE};
    return binary_loop(p, parse_bit_xor, ops, 1);
}

static Node* parse_comparison(Parser* p) {
    static const TokenType ops[] = {TOK_EQ_EQ, TOK_BANG_EQ, TOK_LT, TOK_LT_EQ, TOK_GT, TOK_GT_EQ};
    return binary_loop(p, parse_bit_or, ops, 6);
}

static Node* parse_not(Parser* p) {
    if (match(p, TOK_NOT)) {
        Token* op = previous_token(p);
        Node* n = node(N_UNARY, op->line);
        n->as.unary.op = TOK_NOT;
        n->as.unary.operand = parse_not(p);
        return n;
    }
    return parse_comparison(p);
}

static Node* parse_and(Parser* p) {
    Node* left = parse_not(p);
    while (match(p, TOK_AND)) {
        Token* op = previous_token(p);
        Node* n = node(N_BINARY, op->line);
        n->as.binary.left = left;
        n->as.binary.op = TOK_AND;
        n->as.binary.right = parse_not(p);
        left = n;
    }
    return left;
}

static Node* parse_or(Parser* p) {
    Node* left = parse_and(p);
    while (match(p, TOK_OR)) {
        Token* op = previous_token(p);
        Node* n = node(N_BINARY, op->line);
        n->as.binary.left = left;
        n->as.binary.op = TOK_OR;
        n->as.binary.right = parse_and(p);
        left = n;
    }
    return left;
}

static Node* parse_expression(Parser* p) {
    return parse_or(p);
}

static Node* parse_assignment(Parser* p) {
    Node* expr = parse_expression(p);
    if (match(p, TOK_EQ) || match(p, TOK_PLUS_EQ) || match(p, TOK_MINUS_EQ) ||
        match(p, TOK_STAR_EQ) || match(p, TOK_SLASH_EQ) || match(p, TOK_SLASH_SLASH_EQ) ||
        match(p, TOK_PERCENT_EQ) || match(p, TOK_STAR_STAR_EQ)) {
        Token* op = previous_token(p);
        if (expr->type != N_VAR && expr->type != N_INDEX && expr->type != N_ATTR) {
            error_at(p, op, "invalid assignment target");
        }
        Node* n = node(N_ASSIGN, op->line);
        n->as.assign.target = expr;
        n->as.assign.op = op->type;
        n->as.assign.value = parse_assignment(p);
        return n;
    }
    return expr;
}

static Node* parse_let(Parser* p) {
    Token name = *consume(p, TOK_NAME, "expected variable name after 'let'");
    consume(p, TOK_EQ, "expected '=' after variable name");
    Node* n = node(N_LET, name.line);
    n->as.let.name = token_string(p, &name);
    n->as.let.value = parse_assignment(p);
    return n;
}

static Node* parse_fn(Parser* p) {
    Token name = *consume(p, TOK_NAME, "expected function name");
    consume(p, TOK_LPAREN, "expected '(' after function name");
    ObjString** params = NULL;
    int arity = 0;
    if (!check(p, TOK_RPAREN)) {
        do {
            Token param = *consume(p, TOK_NAME, "expected parameter name");
            params = (ObjString**)realloc(params, sizeof(ObjString*) * (size_t)(arity + 1));
            params[arity++] = token_string(p, &param);
        } while (match(p, TOK_COMMA) && !check(p, TOK_RPAREN));
    }
    consume(p, TOK_RPAREN, "expected ')' after parameters");
    consume(p, TOK_COLON, "expected ':' after function signature");
    Node* n = node(N_FN, name.line);
    n->as.fn.name = token_string(p, &name);
    n->as.fn.params = params;
    n->as.fn.arity = arity;
    n->as.fn.body = parse_suite(p);
    return n;
}

static Node* parse_if_elif(Parser* p, int line) {
    Node* n = node(N_IF, line);
    n->as.ifelse.cond = parse_expression(p);
    consume(p, TOK_COLON, "expected ':' after condition");
    n->as.ifelse.then_branch = parse_suite(p);
    if (match(p, TOK_ELIF)) {
        n->as.ifelse.else_branch = parse_if_elif(p, previous_token(p)->line);
    } else if (match(p, TOK_ELSE)) {
        consume(p, TOK_COLON, "expected ':' after 'else'");
        n->as.ifelse.else_branch = parse_suite(p);
    }
    return n;
}

static Node* parse_if(Parser* p) {
    return parse_if_elif(p, previous_token(p)->line);
}

static Node* parse_while(Parser* p) {
    Node* n = node(N_WHILE, previous_token(p)->line);
    n->as.whileloop.cond = parse_expression(p);
    consume(p, TOK_COLON, "expected ':' after while condition");
    n->as.whileloop.body = parse_suite(p);
    return n;
}

static Node* parse_for(Parser* p) {
    Token name = *consume(p, TOK_NAME, "expected loop variable");
    consume(p, TOK_IN, "expected 'in' in for loop");
    Node* n = node(N_FOR, name.line);
    n->as.forloop.var = token_string(p, &name);
    n->as.forloop.iterable = parse_expression(p);
    consume(p, TOK_COLON, "expected ':' after for loop");
    n->as.forloop.body = parse_suite(p);
    return n;
}

static Node* parse_return(Parser* p) {
    Node* n = node(N_RETURN, previous_token(p)->line);
    if (check(p, TOK_NEWLINE) || check(p, TOK_DEDENT) || check(p, TOK_EOF)) {
        n->as.ret.value = NULL;
    } else {
        n->as.ret.value = parse_assignment(p);
    }
    return n;
}

static Node* parse_suite(Parser* p) {
    if (match(p, TOK_NEWLINE)) {
        skip_newlines(p);
        consume(p, TOK_INDENT, "expected an indented block");
        Node* block = node(N_BLOCK, current_token(p)->line);
        Node** stmts = NULL;
        int count = 0;
        while (!check(p, TOK_DEDENT) && !check(p, TOK_EOF)) {
            skip_newlines(p);
            if (check(p, TOK_DEDENT) || check(p, TOK_EOF)) break;
            Node* stmt = parse_statement(p);
            append_node(&stmts, &count, stmt);
            if (p->had_error) {
                synchronize(p);
                if (check(p, TOK_DEDENT) || check(p, TOK_EOF)) break;
                continue;
            }
            if (match(p, TOK_NEWLINE) || match(p, TOK_SEMICOLON)) {
                skip_newlines(p);
            } else if (check(p, TOK_DEDENT) || check(p, TOK_EOF)) {
                /* end of block */
            } else if (previous_token(p)->type == TOK_DEDENT) {
                /* nested compound statement ended */
            } else {
                error_here(p, "expected newline");
                synchronize(p);
            }
        }
        consume(p, TOK_DEDENT, "expected dedent");
        block->as.block.stmts = stmts;
        block->as.block.count = count;
        return block;
    }
    Node* block = node(N_BLOCK, current_token(p)->line);
    Node** stmts = NULL;
    int count = 0;
    for (;;) {
        if (check(p, TOK_NEWLINE) || check(p, TOK_DEDENT) || check(p, TOK_EOF)) break;
        if (check(p, TOK_ELIF) || check(p, TOK_ELSE)) break;
        Node* stmt = parse_statement(p);
        append_node(&stmts, &count, stmt);
        if (p->had_error) break;
        if (!match(p, TOK_SEMICOLON)) break;
    }
    block->as.block.stmts = stmts;
    block->as.block.count = count;
    return block;
}

static Node* parse_statement(Parser* p) {
    if (match(p, TOK_LET)) return parse_let(p);
    if (match(p, TOK_FN)) return parse_fn(p);
    if (match(p, TOK_IF)) return parse_if(p);
    if (match(p, TOK_WHILE)) return parse_while(p);
    if (match(p, TOK_FOR)) return parse_for(p);
    if (match(p, TOK_RETURN)) return parse_return(p);
    if (match(p, TOK_BREAK)) return node(N_BREAK, previous_token(p)->line);
    if (match(p, TOK_CONTINUE)) return node(N_CONTINUE, previous_token(p)->line);
    if (match(p, TOK_PASS)) return node(N_PASS, previous_token(p)->line);
    if (match(p, TOK_IMPORT)) return parse_import(p);
    int line = current_token(p)->line;
    Node* expr = parse_assignment(p);
    Node* n = node(N_EXPR, line);
    n->as.expr_stmt.expr = expr;
    return n;
}

static Node* parse_program(Parser* p) {
    Node* program = node(N_BLOCK, 1);
    Node** stmts = NULL;
    int count = 0;
    skip_newlines(p);
    while (!at_end(p)) {
        if (check(p, TOK_DEDENT)) { advance(p); continue; }
        Node* stmt = parse_statement(p);
        append_node(&stmts, &count, stmt);
        if (p->had_error) {
            synchronize(p);
            skip_newlines(p);
            continue;
        }
        if (match(p, TOK_NEWLINE) || match(p, TOK_SEMICOLON)) {
            skip_newlines(p);
        } else if (check(p, TOK_EOF)) {
            break;
        } else if (previous_token(p)->type == TOK_DEDENT) {
            /* compound statement finished */
        } else {
            error_here(p, "expected newline");
            synchronize(p);
            skip_newlines(p);
        }
    }
    program->as.block.stmts = stmts;
    program->as.block.count = count;
    return program;
}

Node* isk_parse_ex(VM* vm, TokenArray* tokens, const char* path, bool* ok) {
    Parser p;
    memset(&p, 0, sizeof(p));
    p.vm = vm;
    p.tokens = tokens;
    ImportState imports;
    memset(&imports, 0, sizeof(imports));
    p.imports = &imports;
    if (path && path[0] != '<') dir_of(path, p.base_dir, sizeof(p.base_dir));
    else snprintf(p.base_dir, sizeof(p.base_dir), ".");
    Node* program = parse_program(&p);
    for (int i = 0; i < imports.count; i++) free(imports.paths[i]);
    free(imports.paths);
    *ok = !p.had_error;
    return program;
}

Node* isk_parse(VM* vm, TokenArray* tokens, bool* ok) {
    return isk_parse_ex(vm, tokens, NULL, ok);
}
