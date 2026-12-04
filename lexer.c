#include "lexer.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

typedef struct Lexer {
    VM* vm;
    const char* source;
    int start;
    int current;
    int line;
    bool at_line_start;
    int indent_stack[64];
    int indent_count;
    int pending_dedents;
    int paren_depth;
    bool line_has_token;
    TokenArray* out;
    bool had_error;
} Lexer;

static bool is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_hex(char c) {
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool at_end(Lexer* lx) { return lx->source[lx->current] == '\0'; }
static char peek(Lexer* lx) { return lx->source[lx->current]; }
static char peek_next(Lexer* lx) {
    return lx->source[lx->current] == '\0' ? '\0' : lx->source[lx->current + 1];
}
static char advance(Lexer* lx) { return lx->source[lx->current++]; }
static bool match(Lexer* lx, char expected) {
    if (at_end(lx) || lx->source[lx->current] != expected) return false;
    lx->current++;
    return true;
}

static void lex_error(Lexer* lx, const char* message) {
    if (lx->had_error) return;
    lx->had_error = true;
    lx->out->had_error = true;
    fprintf(stderr, "[line %d] Syntax error: %s\n", lx->line, message);
}

static void add_token(Lexer* lx, TokenType type) {
    TokenArray* array = lx->out;
    if (array->count >= array->capacity) {
        array->capacity = array->capacity < 64 ? 64 : array->capacity * 2;
        array->tokens = (Token*)realloc(array->tokens, sizeof(Token) * (size_t)array->capacity);
        if (!array->tokens) { fprintf(stderr, "iskra: out of memory\n"); exit(70); }
    }
    Token* token = &array->tokens[array->count++];
    token->type = type;
    token->start = lx->source + lx->start;
    token->length = lx->current - lx->start;
    token->line = lx->line;
    token->literal = ISK_NIL;
}

static void add_token_value(Lexer* lx, TokenType type, Value value) {
    add_token(lx, type);
    lx->out->tokens[lx->out->count - 1].literal = value;
}

static TokenType keyword_type(const char* start, int length) {
    struct { const char* word; TokenType type; } keywords[] = {
        {"let", TOK_LET}, {"fn", TOK_FN}, {"if", TOK_IF}, {"elif", TOK_ELIF},
        {"else", TOK_ELSE}, {"while", TOK_WHILE}, {"for", TOK_FOR}, {"in", TOK_IN},
        {"return", TOK_RETURN}, {"break", TOK_BREAK}, {"continue", TOK_CONTINUE},
        {"true", TOK_TRUE}, {"false", TOK_FALSE}, {"nil", TOK_NIL},
        {"and", TOK_AND}, {"or", TOK_OR}, {"not", TOK_NOT}, {"pass", TOK_PASS},
        {"import", TOK_IMPORT},
    };
    for (size_t i = 0; i < sizeof(keywords) / sizeof(keywords[0]); i++) {
        if ((int)strlen(keywords[i].word) == length &&
            memcmp(keywords[i].word, start, (size_t)length) == 0)
            return keywords[i].type;
    }
    return TOK_NAME;
}

static void append_utf8(StringBuilder* sb, uint32_t cp) {
    if (cp <= 0x7f) {
        isk_sb_append_char(sb, (char)cp);
    } else if (cp <= 0x7ff) {
        isk_sb_append_char(sb, (char)(0xc0 | (cp >> 6)));
        isk_sb_append_char(sb, (char)(0x80 | (cp & 0x3f)));
    } else if (cp <= 0xffff) {
        isk_sb_append_char(sb, (char)(0xe0 | (cp >> 12)));
        isk_sb_append_char(sb, (char)(0x80 | ((cp >> 6) & 0x3f)));
        isk_sb_append_char(sb, (char)(0x80 | (cp & 0x3f)));
    } else {
        isk_sb_append_char(sb, (char)(0xf0 | (cp >> 18)));
        isk_sb_append_char(sb, (char)(0x80 | ((cp >> 12) & 0x3f)));
        isk_sb_append_char(sb, (char)(0x80 | ((cp >> 6) & 0x3f)));
        isk_sb_append_char(sb, (char)(0x80 | (cp & 0x3f)));
    }
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool scan_string(Lexer* lx, char quote, bool fstring) {
    bool triple = false;
    if (peek(lx) == quote && peek_next(lx) == quote) {
        advance(lx);
        advance(lx);
        triple = true;
    }
    StringBuilder sb;
    isk_sb_init(&sb);
    for (;;) {
        if (at_end(lx)) {
            isk_sb_free(&sb);
            lex_error(lx, "unterminated string");
            return false;
        }
        char c = advance(lx);
        if (c == quote) {
            if (triple) {
                if (peek(lx) == quote && peek_next(lx) == quote) {
                    advance(lx);
                    advance(lx);
                    break;
                }
                isk_sb_append_char(&sb, c);
                continue;
            }
            break;
        }
        if (c == '\n') {
            if (!triple) {
                isk_sb_free(&sb);
                lex_error(lx, "unterminated string");
                return false;
            }
            lx->line++;
            isk_sb_append_char(&sb, c);
            continue;
        }
        if (c == '\\') {
            if (at_end(lx)) { isk_sb_free(&sb); lex_error(lx, "unterminated escape"); return false; }
            char e = advance(lx);
            switch (e) {
                case 'n': isk_sb_append_char(&sb, '\n'); break;
                case 't': isk_sb_append_char(&sb, '\t'); break;
                case 'r': isk_sb_append_char(&sb, '\r'); break;
                case '0': isk_sb_append_char(&sb, '\0'); break;
                case 'a': isk_sb_append_char(&sb, '\a'); break;
                case 'b': isk_sb_append_char(&sb, '\b'); break;
                case 'f': isk_sb_append_char(&sb, '\f'); break;
                case 'v': isk_sb_append_char(&sb, '\v'); break;
                case '\\': isk_sb_append_char(&sb, '\\'); break;
                case '\'': isk_sb_append_char(&sb, '\''); break;
                case '"': isk_sb_append_char(&sb, '"'); break;
                case '\n': lx->line++; break;
                case 'x': {
                    int a = hex_digit(peek(lx)); if (a >= 0) advance(lx);
                    int b = hex_digit(peek(lx)); if (b >= 0) advance(lx);
                    if (a < 0 || b < 0) { isk_sb_free(&sb); lex_error(lx, "bad \\x escape"); return false; }
                    isk_sb_append_char(&sb, (char)((a << 4) | b));
                    break;
                }
                case 'u': {
                    uint32_t cp = 0;
                    for (int i = 0; i < 4; i++) {
                        int h = hex_digit(peek(lx));
                        if (h < 0) { isk_sb_free(&sb); lex_error(lx, "bad \\u escape"); return false; }
                        cp = cp * 16 + (uint32_t)h;
                        advance(lx);
                    }
                    append_utf8(&sb, cp);
                    break;
                }
                default:
                    isk_sb_append_char(&sb, e);
                    break;
            }
            continue;
        }
        isk_sb_append_char(&sb, c);
    }
    int len;
    char* text = isk_sb_take(&sb, &len);
    ObjString* string = isk_string_take(lx->vm, text, len);
    add_token_value(lx, fstring ? TOK_FSTRING : TOK_STRING, ISK_OBJ(string));
    return true;
}

static void scan_number(Lexer* lx) {
    bool is_float = false;
    bool is_hex_num = false;
    if (lx->source[lx->start] == '0' && (peek(lx) == 'x' || peek(lx) == 'X')) {
        advance(lx);
        is_hex_num = true;
        while (is_hex(peek(lx)) || peek(lx) == '_') advance(lx);
    } else if (lx->source[lx->start] == '0' && (peek(lx) == 'b' || peek(lx) == 'B')) {
        advance(lx);
        is_hex_num = true;
        while (peek(lx) == '0' || peek(lx) == '1' || peek(lx) == '_') advance(lx);
    } else if (lx->source[lx->start] == '0' && (peek(lx) == 'o' || peek(lx) == 'O')) {
        advance(lx);
        is_hex_num = true;
        while ((peek(lx) >= '0' && peek(lx) <= '7') || peek(lx) == '_') advance(lx);
    } else {
        while (is_digit(peek(lx)) || peek(lx) == '_') advance(lx);
        if (peek(lx) == '.' && is_digit(peek_next(lx))) {
            is_float = true;
            advance(lx);
            while (is_digit(peek(lx)) || peek(lx) == '_') advance(lx);
        }
        if (peek(lx) == 'e' || peek(lx) == 'E') {
            int save = lx->current;
            advance(lx);
            if (peek(lx) == '+' || peek(lx) == '-') advance(lx);
            if (is_digit(peek(lx))) {
                is_float = true;
                while (is_digit(peek(lx)) || peek(lx) == '_') advance(lx);
            } else {
                lx->current = save;
            }
        }
    }
    int length = lx->current - lx->start;
    char buffer[128];
    if (length >= (int)sizeof(buffer)) length = (int)sizeof(buffer) - 1;
    int out = 0;
    for (int i = 0; i < length; i++) {
        char c = lx->source[lx->start + i];
        if (c != '_') buffer[out++] = c;
    }
    buffer[out] = '\0';
    if (is_float) {
        double value = strtod(buffer, NULL);
        add_token_value(lx, TOK_FLOAT, ISK_FLOAT(value));
    } else {
        int base = 10;
        const char* digits = buffer;
        if (is_hex_num) {
            if (buffer[1] == 'x' || buffer[1] == 'X') { base = 16; digits = buffer + 2; }
            else if (buffer[1] == 'b' || buffer[1] == 'B') { base = 2; digits = buffer + 2; }
            else if (buffer[1] == 'o' || buffer[1] == 'O') { base = 8; digits = buffer + 2; }
        }
        int64_t value = (int64_t)strtoll(digits, NULL, base);
        add_token_value(lx, TOK_INT, ISK_INT(value));
    }
}

static void scan_identifier(Lexer* lx) {
    while (is_alpha(peek(lx)) || is_digit(peek(lx))) advance(lx);
    add_token(lx, keyword_type(lx->source + lx->start, lx->current - lx->start));
}

static void scan_token(Lexer* lx) {
    char c = advance(lx);
    switch (c) {
        case ' ': case '\t': case '\r': return;
        case '\n':
            if (lx->paren_depth == 0) {
                if (lx->line_has_token) add_token(lx, TOK_NEWLINE);
                lx->line_has_token = false;
            }
            lx->line++;
            lx->at_line_start = true;
            return;
        case '#':
            while (!at_end(lx) && peek(lx) != '\n') advance(lx);
            return;
        case ';':
            if (lx->paren_depth == 0) {
                add_token(lx, TOK_SEMICOLON);
            }
            return;
        case '(': lx->paren_depth++; add_token(lx, TOK_LPAREN); break;
        case ')': if (lx->paren_depth > 0) lx->paren_depth--; add_token(lx, TOK_RPAREN); break;
        case '[': lx->paren_depth++; add_token(lx, TOK_LBRACKET); break;
        case ']': if (lx->paren_depth > 0) lx->paren_depth--; add_token(lx, TOK_RBRACKET); break;
        case '{': lx->paren_depth++; add_token(lx, TOK_LBRACE); break;
        case '}': if (lx->paren_depth > 0) lx->paren_depth--; add_token(lx, TOK_RBRACE); break;
        case ',': add_token(lx, TOK_COMMA); break;
        case ':': add_token(lx, TOK_COLON); break;
        case '.': add_token(lx, TOK_DOT); break;
        case '~': add_token(lx, TOK_TILDE); break;
        case '+':
            add_token(lx, match(lx, '=') ? TOK_PLUS_EQ : TOK_PLUS);
            break;
        case '-':
            add_token(lx, match(lx, '=') ? TOK_MINUS_EQ : TOK_MINUS);
            break;
        case '*':
            if (match(lx, '*')) add_token(lx, match(lx, '=') ? TOK_STAR_STAR_EQ : TOK_STAR_STAR);
            else add_token(lx, match(lx, '=') ? TOK_STAR_EQ : TOK_STAR);
            break;
        case '/':
            if (match(lx, '/')) add_token(lx, match(lx, '=') ? TOK_SLASH_SLASH_EQ : TOK_SLASH_SLASH);
            else add_token(lx, match(lx, '=') ? TOK_SLASH_EQ : TOK_SLASH);
            break;
        case '%':
            add_token(lx, match(lx, '=') ? TOK_PERCENT_EQ : TOK_PERCENT);
            break;
        case '=':
            add_token(lx, match(lx, '=') ? TOK_EQ_EQ : TOK_EQ);
            break;
        case '!':
            add_token(lx, match(lx, '=') ? TOK_BANG_EQ : TOK_BANG);
            break;
        case '<':
            if (match(lx, '<')) add_token(lx, TOK_LT_LT);
            else add_token(lx, match(lx, '=') ? TOK_LT_EQ : TOK_LT);
            break;
        case '>':
            if (match(lx, '>')) add_token(lx, TOK_GT_GT);
            else add_token(lx, match(lx, '=') ? TOK_GT_EQ : TOK_GT);
            break;
        case '&': add_token(lx, TOK_AMP); break;
        case '|': add_token(lx, TOK_PIPE); break;
        case '^': add_token(lx, TOK_CARET); break;
        case '"': case '\'':
            lx->line_has_token = true;
            scan_string(lx, c, false);
            return;
        default:
            if (is_digit(c)) {
                lx->line_has_token = true;
                scan_number(lx);
                return;
            }
            if (c == '.' && is_digit(peek(lx))) {
                lx->line_has_token = true;
                scan_number(lx);
                return;
            }
            if (is_alpha(c)) {
                lx->line_has_token = true;
                if (c == 'f' && (peek(lx) == '"' || peek(lx) == '\'')) {
                    char quote = advance(lx);
                    scan_string(lx, quote, true);
                    return;
                }
                scan_identifier(lx);
                return;
            }
            lex_error(lx, "unexpected character");
            return;
    }
    lx->line_has_token = true;
}

bool isk_tokenize(VM* vm, const char* source, TokenArray* out) {
    Lexer lx;
    memset(&lx, 0, sizeof(lx));
    lx.vm = vm;
    lx.source = source;
    lx.line = 1;
    lx.at_line_start = true;
    lx.indent_stack[0] = 0;
    lx.indent_count = 1;
    lx.out = out;
    out->tokens = NULL;
    out->count = 0;
    out->capacity = 0;
    out->had_error = false;
    out->source = source;

    while (!at_end(&lx)) {
        if (lx.pending_dedents > 0) {
            lx.pending_dedents--;
            add_token(&lx, TOK_DEDENT);
            continue;
        }
        if (lx.at_line_start && lx.paren_depth == 0) {
            int indent = 0;
            while (peek(&lx) == ' ' || peek(&lx) == '\t' || peek(&lx) == '\r') {
                if (peek(&lx) == '\t') indent += 4;
                else if (peek(&lx) == ' ') indent++;
                advance(&lx);
            }
            if (peek(&lx) == '#' || peek(&lx) == '\n' || at_end(&lx)) {
                while (!at_end(&lx) && peek(&lx) != '\n') advance(&lx);
                if (!at_end(&lx)) { advance(&lx); lx.line++; }
                continue;
            }
            int top = lx.indent_stack[lx.indent_count - 1];
            if (indent > top) {
                if (lx.indent_count >= 64) {
                    lex_error(&lx, "too many indentation levels");
                    break;
                }
                lx.indent_stack[lx.indent_count++] = indent;
                add_token(&lx, TOK_INDENT);
                lx.at_line_start = false;
                continue;
            }
            if (indent < top) {
                while (lx.indent_count > 1 && lx.indent_stack[lx.indent_count - 1] > indent) {
                    lx.indent_count--;
                    lx.pending_dedents++;
                }
                if (lx.indent_stack[lx.indent_count - 1] != indent) {
                    lex_error(&lx, "inconsistent indentation");
                    break;
                }
                lx.at_line_start = false;
                continue;
            }
            lx.at_line_start = false;
        }
        lx.start = lx.current;
        scan_token(&lx);
    }
    while (lx.indent_count > 1) {
        lx.indent_count--;
        add_token(&lx, TOK_DEDENT);
    }
    lx.start = lx.current;
    add_token(&lx, TOK_EOF);
    return !lx.had_error;
}

void isk_tokens_free(TokenArray* array) {
    free(array->tokens);
    array->tokens = NULL;
    array->count = array->capacity = 0;
}

const char* isk_token_name(TokenType type) {
    switch (type) {
        case TOK_EOF: return "end of file";
        case TOK_NEWLINE: return "newline";
        case TOK_INDENT: return "indent";
        case TOK_DEDENT: return "dedent";
        case TOK_NAME: return "name";
        case TOK_INT: return "integer";
        case TOK_FLOAT: return "float";
        case TOK_STRING: return "string";
        case TOK_FSTRING: return "f-string";
        case TOK_LET: return "let";
        case TOK_FN: return "fn";
        case TOK_IF: return "if";
        case TOK_ELIF: return "elif";
        case TOK_ELSE: return "else";
        case TOK_WHILE: return "while";
        case TOK_FOR: return "for";
        case TOK_IN: return "in";
        case TOK_RETURN: return "return";
        case TOK_BREAK: return "break";
        case TOK_CONTINUE: return "continue";
        case TOK_TRUE: return "true";
        case TOK_FALSE: return "false";
        case TOK_NIL: return "nil";
        case TOK_AND: return "and";
        case TOK_OR: return "or";
        case TOK_NOT: return "not";
        case TOK_PASS: return "pass";
        case TOK_IMPORT: return "import";
        case TOK_PLUS: return "+";
        case TOK_MINUS: return "-";
        case TOK_STAR: return "*";
        case TOK_SLASH: return "/";
        case TOK_SLASH_SLASH: return "//";
        case TOK_PERCENT: return "%";
        case TOK_STAR_STAR: return "**";
        case TOK_EQ: return "=";
        case TOK_EQ_EQ: return "==";
        case TOK_BANG: return "!";
        case TOK_BANG_EQ: return "!=";
        case TOK_LT: return "<";
        case TOK_LT_EQ: return "<=";
        case TOK_GT: return ">";
        case TOK_GT_EQ: return ">=";
        case TOK_PLUS_EQ: return "+=";
        case TOK_MINUS_EQ: return "-=";
        case TOK_STAR_EQ: return "*=";
        case TOK_SLASH_EQ: return "/=";
        case TOK_SLASH_SLASH_EQ: return "//=";
        case TOK_PERCENT_EQ: return "%=";
        case TOK_STAR_STAR_EQ: return "**=";
        case TOK_AMP: return "&";
        case TOK_PIPE: return "|";
        case TOK_CARET: return "^";
        case TOK_TILDE: return "~";
        case TOK_LT_LT: return "<<";
        case TOK_GT_GT: return ">>";
        case TOK_LPAREN: return "(";
        case TOK_RPAREN: return ")";
        case TOK_LBRACKET: return "[";
        case TOK_RBRACKET: return "]";
        case TOK_LBRACE: return "{";
        case TOK_RBRACE: return "}";
        case TOK_COMMA: return ",";
        case TOK_COLON: return ":";
        case TOK_DOT: return ".";
        case TOK_SEMICOLON: return ";";
    }
    return "token";
}
