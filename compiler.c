#include "compiler.h"
#include "opcodes.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

typedef struct {
    ObjString* name;
    int depth;
    bool captured;
} Local;

typedef struct {
    uint8_t index;
    bool is_local;
} UpvalueDesc;

typedef struct LoopCtx {
    int start;
    int continue_target;
    int scope_depth;
    bool is_for;
    int* breaks;
    int break_count;
    int* continues;
    int continue_count;
    struct LoopCtx* enclosing;
} LoopCtx;

typedef struct Compiler {
    struct Compiler* enclosing;
    VM* vm;
    ObjFunction* function;
    Local locals[ISK_MAX_LOCALS];
    int local_count;
    int scope_depth;
    UpvalueDesc upvalues[ISK_MAX_UPVALUES];
    int upvalue_count;
    bool is_script;
    LoopCtx* loop;
    bool* failed;
} Compiler;

static void compile_error(Compiler* c, int line, const char* fmt, ...) {
    if (*c->failed) return;
    *c->failed = true;
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "[line %d] Compile error: ", line);
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);
}

static Chunk* current_chunk(Compiler* c) { return &c->function->chunk; }

static int emit(Compiler* c, OpCode op, int a, int b, int line) {
    Chunk* chunk = current_chunk(c);
    if (chunk->count >= chunk->capacity) {
        int old = chunk->capacity;
        chunk->capacity = old < 16 ? 16 : old * 2;
        chunk->code = (Instruction*)isk_realloc(c->vm, chunk->code,
            sizeof(Instruction) * (size_t)old,
            sizeof(Instruction) * (size_t)chunk->capacity);
    }
    int index = chunk->count++;
    chunk->code[index].op = (uint8_t)op;
    chunk->code[index].a = a;
    chunk->code[index].b = b;
    chunk->code[index].line = line;
    return index;
}

static int add_constant(Compiler* c, Value value, int line) {
    Chunk* chunk = current_chunk(c);
    if (chunk->const_count >= ISK_MAX_CONSTANTS) {
        compile_error(c, line, "too many constants in one function");
        return 0;
    }
    if (chunk->const_count >= chunk->const_capacity) {
        int old = chunk->const_capacity;
        chunk->const_capacity = old < 16 ? 16 : old * 2;
        chunk->constants = (Value*)isk_realloc(c->vm, chunk->constants,
            sizeof(Value) * (size_t)old,
            sizeof(Value) * (size_t)chunk->const_capacity);
    }
    chunk->constants[chunk->const_count] = value;
    return chunk->const_count++;
}

static void emit_constant(Compiler* c, Value value, int line) {
    emit(c, OP_CONST, add_constant(c, value, line), 0, line);
}

static int identifier_constant(Compiler* c, ObjString* name, int line) {
    return add_constant(c, ISK_OBJ(name), line);
}

static int emit_jump(Compiler* c, OpCode op, int line) {
    return emit(c, op, 0, 0, line);
}

static void patch_jump(Compiler* c, int index) {
    int offset = current_chunk(c)->count - (index + 1);
    current_chunk(c)->code[index].a = offset;
}

static void emit_loop(Compiler* c, int target, int line) {
    int index = emit(c, OP_JUMP, 0, 0, line);
    current_chunk(c)->code[index].a = target - (index + 1);
}

static void begin_scope(Compiler* c) { c->scope_depth++; }

static void end_scope(Compiler* c, int line) {
    c->scope_depth--;
    while (c->local_count > 0 &&
           c->locals[c->local_count - 1].depth > c->scope_depth) {
        Local* local = &c->locals[c->local_count - 1];
        emit(c, local->captured ? OP_CLOSE_UPVALUE : OP_POP, 0, 0, line);
        c->local_count--;
    }
}

static int declare_local(Compiler* c, ObjString* name, int line) {
    if (c->local_count >= ISK_MAX_LOCALS) {
        compile_error(c, line, "too many local variables in function");
        return 0;
    }
    int index = c->local_count++;
    c->locals[index].name = name;
    c->locals[index].depth = c->scope_depth;
    c->locals[index].captured = false;
    return index;
}

static int resolve_local(Compiler* c, ObjString* name) {
    for (int i = c->local_count - 1; i >= 0; i--) {
        Local* local = &c->locals[i];
        if (local->name && local->name->length == name->length &&
            memcmp(local->name->chars, name->chars, (size_t)name->length) == 0)
            return i;
    }
    return -1;
}

static int add_upvalue(Compiler* c, int index, bool is_local) {
    for (int i = 0; i < c->upvalue_count; i++) {
        if (c->upvalues[i].index == index && c->upvalues[i].is_local == is_local)
            return i;
    }
    if (c->upvalue_count >= ISK_MAX_UPVALUES) {
        compile_error(c, 0, "too many captured variables");
        return 0;
    }
    int slot = c->upvalue_count++;
    c->upvalues[slot].index = (uint8_t)index;
    c->upvalues[slot].is_local = is_local;
    return slot;
}

static int resolve_upvalue(Compiler* c, ObjString* name) {
    if (!c->enclosing) return -1;
    int local = resolve_local(c->enclosing, name);
    if (local >= 0) {
        c->enclosing->locals[local].captured = true;
        return add_upvalue(c, local, true);
    }
    int upvalue = resolve_upvalue(c->enclosing, name);
    if (upvalue >= 0) return add_upvalue(c, upvalue, false);
    return -1;
}

static void emit_get_var(Compiler* c, ObjString* name, int line) {
    int slot = resolve_local(c, name);
    if (slot >= 0) { emit(c, OP_GET_LOCAL, slot, 0, line); return; }
    int upvalue = resolve_upvalue(c, name);
    if (upvalue >= 0) { emit(c, OP_GET_UPVAL, upvalue, 0, line); return; }
    emit(c, OP_GET_GLOBAL, identifier_constant(c, name, line), 0, line);
}

static void emit_set_var(Compiler* c, ObjString* name, int line) {
    int slot = resolve_local(c, name);
    if (slot >= 0) { emit(c, OP_SET_LOCAL, slot, 0, line); return; }
    int upvalue = resolve_upvalue(c, name);
    if (upvalue >= 0) { emit(c, OP_SET_UPVAL, upvalue, 0, line); return; }
    emit(c, OP_SET_GLOBAL, identifier_constant(c, name, line), 0, line);
}

static void emit_define_var(Compiler* c, ObjString* name, int line) {
    if (c->is_script && c->scope_depth == 0) {
        emit(c, OP_DEFINE_GLOBAL, identifier_constant(c, name, line), 0, line);
    } else {
        declare_local(c, name, line);
    }
}

static void emit_binary_op(Compiler* c, TokenType op, int line) {
    switch (op) {
        case TOK_PLUS: emit(c, OP_ADD, 0, 0, line); break;
        case TOK_MINUS: emit(c, OP_SUB, 0, 0, line); break;
        case TOK_STAR: emit(c, OP_MUL, 0, 0, line); break;
        case TOK_SLASH: emit(c, OP_DIV, 0, 0, line); break;
        case TOK_SLASH_SLASH: emit(c, OP_FLOORDIV, 0, 0, line); break;
        case TOK_PERCENT: emit(c, OP_MOD, 0, 0, line); break;
        case TOK_STAR_STAR: emit(c, OP_POW, 0, 0, line); break;
        case TOK_EQ_EQ: emit(c, OP_EQ, 0, 0, line); break;
        case TOK_BANG_EQ: emit(c, OP_NEQ, 0, 0, line); break;
        case TOK_LT: emit(c, OP_LT, 0, 0, line); break;
        case TOK_LT_EQ: emit(c, OP_LE, 0, 0, line); break;
        case TOK_GT: emit(c, OP_GT, 0, 0, line); break;
        case TOK_GT_EQ: emit(c, OP_GE, 0, 0, line); break;
        case TOK_AMP: emit(c, OP_BAND, 0, 0, line); break;
        case TOK_PIPE: emit(c, OP_BOR, 0, 0, line); break;
        case TOK_CARET: emit(c, OP_BXOR, 0, 0, line); break;
        case TOK_LT_LT: emit(c, OP_SHL, 0, 0, line); break;
        case TOK_GT_GT: emit(c, OP_SHR, 0, 0, line); break;
        default: break;
    }
}

static TokenType compound_binary(TokenType op) {
    switch (op) {
        case TOK_PLUS_EQ: return TOK_PLUS;
        case TOK_MINUS_EQ: return TOK_MINUS;
        case TOK_STAR_EQ: return TOK_STAR;
        case TOK_SLASH_EQ: return TOK_SLASH;
        case TOK_SLASH_SLASH_EQ: return TOK_SLASH_SLASH;
        case TOK_PERCENT_EQ: return TOK_PERCENT;
        case TOK_STAR_STAR_EQ: return TOK_STAR_STAR;
        default: return op;
    }
}

static void compile_expr(Compiler* c, Node* node);
static void compile_stmt(Compiler* c, Node* node);
static ObjFunction* compile_function(Compiler* enclosing, ObjString* name,
                                     int arity, Node* body, ObjString** params);

static void add_jump(int** array, int* count, int index) {
    *array = (int*)realloc(*array, sizeof(int) * (size_t)(*count + 1));
    (*array)[(*count)++] = index;
}

static void emit_pop_locals_above(Compiler* c, int depth, int line) {
    for (int i = c->local_count - 1; i >= 0 && c->locals[i].depth > depth; i--) {
        emit(c, c->locals[i].captured ? OP_CLOSE_UPVALUE : OP_POP, 0, 0, line);
    }
}

static void emit_pop_locals_at_or_above(Compiler* c, int depth, int line) {
    for (int i = c->local_count - 1; i >= 0 && c->locals[i].depth >= depth; i--) {
        emit(c, c->locals[i].captured ? OP_CLOSE_UPVALUE : OP_POP, 0, 0, line);
    }
}

static void compile_break(Compiler* c, int line) {
    if (!c->loop) { compile_error(c, line, "'break' outside of a loop"); return; }
    LoopCtx* loop = c->loop;
    if (loop->is_for) {
        emit_pop_locals_at_or_above(c, loop->scope_depth, line);
        emit(c, OP_POP, 0, 0, line);
    } else {
        emit_pop_locals_above(c, loop->scope_depth, line);
    }
    add_jump(&loop->breaks, &loop->break_count, emit_jump(c, OP_JUMP, line));
}

static void compile_continue(Compiler* c, int line) {
    if (!c->loop) { compile_error(c, line, "'continue' outside of a loop"); return; }
    LoopCtx* loop = c->loop;
    emit_pop_locals_above(c, loop->scope_depth, line);
    if (loop->is_for) {
        add_jump(&loop->continues, &loop->continue_count, emit_jump(c, OP_JUMP, line));
    } else {
        emit_loop(c, loop->start, line);
    }
}

static void compile_while(Compiler* c, Node* node) {
    int start = current_chunk(c)->count;
    compile_expr(c, node->as.whileloop.cond);
    int exit_jump = emit_jump(c, OP_JUMP_IF_FALSE, node->line);
    emit(c, OP_POP, 0, 0, node->line);

    LoopCtx loop;
    memset(&loop, 0, sizeof(loop));
    loop.start = start;
    loop.scope_depth = c->scope_depth;
    loop.is_for = false;
    loop.enclosing = c->loop;
    c->loop = &loop;

    compile_stmt(c, node->as.whileloop.body);
    emit_loop(c, start, node->line);

    patch_jump(c, exit_jump);
    emit(c, OP_POP, 0, 0, node->line);
    int break_target = current_chunk(c)->count;
    for (int i = 0; i < loop.break_count; i++)
        current_chunk(c)->code[loop.breaks[i]].a = break_target - (loop.breaks[i] + 1);
    free(loop.breaks);
    free(loop.continues);
    c->loop = loop.enclosing;
}

static void compile_for(Compiler* c, Node* node) {
    compile_expr(c, node->as.forloop.iterable);
    emit(c, OP_ITER_NEW, 0, 0, node->line);
    declare_local(c, NULL, node->line);
    begin_scope(c);
    int start = current_chunk(c)->count;
    int exit_jump = emit(c, OP_ITER_NEXT, 0, 0, node->line);
    declare_local(c, node->as.forloop.var, node->line);

    LoopCtx loop;
    memset(&loop, 0, sizeof(loop));
    loop.start = start;
    loop.scope_depth = c->scope_depth;
    loop.is_for = true;
    loop.enclosing = c->loop;
    c->loop = &loop;

    compile_stmt(c, node->as.forloop.body);

    int continue_target = current_chunk(c)->count;
    emit_pop_locals_at_or_above(c, loop.scope_depth, node->line);
    emit_loop(c, start, node->line);

    patch_jump(c, exit_jump);
    int break_target = current_chunk(c)->count;
    for (int i = 0; i < loop.break_count; i++)
        current_chunk(c)->code[loop.breaks[i]].a = break_target - (loop.breaks[i] + 1);
    for (int i = 0; i < loop.continue_count; i++)
        current_chunk(c)->code[loop.continues[i]].a = continue_target - (loop.continues[i] + 1);
    free(loop.breaks);
    free(loop.continues);
    c->loop = loop.enclosing;
    c->local_count--;
    c->scope_depth--;
    c->local_count--;
}

static void compile_if(Compiler* c, Node* node) {
    compile_expr(c, node->as.ifelse.cond);
    int else_jump = emit_jump(c, OP_JUMP_IF_FALSE, node->line);
    emit(c, OP_POP, 0, 0, node->line);
    compile_stmt(c, node->as.ifelse.then_branch);
    int end_jump = emit_jump(c, OP_JUMP, node->line);
    patch_jump(c, else_jump);
    emit(c, OP_POP, 0, 0, node->line);
    if (node->as.ifelse.else_branch) compile_stmt(c, node->as.ifelse.else_branch);
    patch_jump(c, end_jump);
}

static void compile_assignment(Compiler* c, Node* node) {
    Node* target = node->as.assign.target;
    Node* value = node->as.assign.value;
    TokenType op = node->as.assign.op;
    if (target->type == N_VAR) {
        ObjString* name = target->as.var.name;
        if (op == TOK_EQ) {
            compile_expr(c, value);
        } else {
            emit_get_var(c, name, node->line);
            compile_expr(c, value);
            emit_binary_op(c, compound_binary(op), node->line);
        }
        emit_set_var(c, name, node->line);
        return;
    }
    if (target->type == N_INDEX) {
        compile_expr(c, target->as.index.object);
        compile_expr(c, target->as.index.index);
    } else if (target->type == N_ATTR) {
        compile_expr(c, target->as.attr.object);
        emit_constant(c, ISK_OBJ(target->as.attr.name), node->line);
    } else {
        compile_error(c, node->line, "invalid assignment target");
        return;
    }
    if (op != TOK_EQ) {
        emit(c, OP_DUP2, 0, 0, node->line);
        emit(c, OP_GET_INDEX, 0, 0, node->line);
        compile_expr(c, value);
        emit_binary_op(c, compound_binary(op), node->line);
    } else {
        compile_expr(c, value);
    }
    emit(c, OP_SET_INDEX, 0, 0, node->line);
}

static void compile_fn_decl(Compiler* c, Node* node) {
    ObjString* name = node->as.fn.name;
    bool global = c->is_script && c->scope_depth == 0;
    int slot = -1;
    if (!global) {
        emit(c, OP_NIL, 0, 0, node->line);
        slot = declare_local(c, name, node->line);
    }
    ObjFunction* function = compile_function(c, name, node->as.fn.arity,
                                              node->as.fn.body, node->as.fn.params);
    int const_index = add_constant(c, ISK_OBJ(function), node->line);
    emit(c, OP_CLOSURE, const_index, 0, node->line);
    if (global) {
        emit(c, OP_DEFINE_GLOBAL, identifier_constant(c, name, node->line), 0, node->line);
    } else {
        emit(c, OP_SET_LOCAL, slot, 0, node->line);
        emit(c, OP_POP, 0, 0, node->line);
    }
}

static void compile_expr(Compiler* c, Node* node) {
    if (*c->failed || !node) return;
    switch (node->type) {
        case N_NIL: emit(c, OP_NIL, 0, 0, node->line); break;
        case N_BOOL: emit(c, ISK_AS_BOOL(node->as.literal.value) ? OP_TRUE : OP_FALSE, 0, 0, node->line); break;
        case N_INT: case N_FLOAT: case N_STRING:
            emit_constant(c, node->as.literal.value, node->line);
            break;
        case N_FSTRING: {
            int emitted = 0;
            for (int i = 0; i < node->as.fstring.count; i++) {
                Node* part = node->as.fstring.parts[i];
                if (node->as.fstring.is_expr[i]) {
                    compile_expr(c, part);
                    emit(c, OP_TO_STR, 0, 0, node->line);
                } else {
                    emit_constant(c, part->as.literal.value, node->line);
                }
                if (emitted > 0) emit(c, OP_ADD, 0, 0, node->line);
                emitted++;
            }
            if (emitted == 0) emit_constant(c, ISK_OBJ(isk_string_new(c->vm, "", 0)), node->line);
            break;
        }
        case N_VAR: emit_get_var(c, node->as.var.name, node->line); break;
        case N_BINARY: {
            TokenType op = node->as.binary.op;
            if (op == TOK_AND) {
                compile_expr(c, node->as.binary.left);
                int jump = emit_jump(c, OP_JUMP_IF_FALSE, node->line);
                emit(c, OP_POP, 0, 0, node->line);
                compile_expr(c, node->as.binary.right);
                patch_jump(c, jump);
            } else if (op == TOK_OR) {
                compile_expr(c, node->as.binary.left);
                int jump = emit_jump(c, OP_JUMP_IF_TRUE, node->line);
                emit(c, OP_POP, 0, 0, node->line);
                compile_expr(c, node->as.binary.right);
                patch_jump(c, jump);
            } else {
                compile_expr(c, node->as.binary.left);
                compile_expr(c, node->as.binary.right);
                emit_binary_op(c, op, node->line);
            }
            break;
        }
        case N_UNARY: {
            compile_expr(c, node->as.unary.operand);
            switch (node->as.unary.op) {
                case TOK_MINUS: emit(c, OP_NEG, 0, 0, node->line); break;
                case TOK_TILDE: emit(c, OP_BNOT, 0, 0, node->line); break;
                case TOK_NOT: emit(c, OP_NOT, 0, 0, node->line); break;
                case TOK_PLUS: break;
                default: break;
            }
            break;
        }
        case N_CALL: {
            compile_expr(c, node->as.call.callee);
            for (int i = 0; i < node->as.call.argc; i++) compile_expr(c, node->as.call.args[i]);
            emit(c, OP_CALL, node->as.call.argc, 0, node->line);
            break;
        }
        case N_INDEX:
            compile_expr(c, node->as.index.object);
            compile_expr(c, node->as.index.index);
            emit(c, OP_GET_INDEX, 0, 0, node->line);
            break;
        case N_ATTR:
            compile_expr(c, node->as.attr.object);
            emit_constant(c, ISK_OBJ(node->as.attr.name), node->line);
            emit(c, OP_GET_INDEX, 0, 0, node->line);
            break;
        case N_LIST:
            for (int i = 0; i < node->as.list.count; i++) compile_expr(c, node->as.list.items[i]);
            emit(c, OP_BUILD_LIST, node->as.list.count, 0, node->line);
            break;
        case N_MAP:
            for (int i = 0; i < node->as.map.count; i++) {
                compile_expr(c, node->as.map.keys[i]);
                compile_expr(c, node->as.map.values[i]);
            }
            emit(c, OP_BUILD_MAP, node->as.map.count, 0, node->line);
            break;
        case N_ASSIGN: compile_assignment(c, node); break;
        default:
            compile_error(c, node->line, "expression is not supported here");
            break;
    }
}

static void compile_stmt(Compiler* c, Node* node) {
    if (*c->failed || !node) return;
    switch (node->type) {
        case N_LET:
            compile_expr(c, node->as.let.value);
            emit_define_var(c, node->as.let.name, node->line);
            break;
        case N_FN: compile_fn_decl(c, node); break;
        case N_IF: compile_if(c, node); break;
        case N_WHILE: compile_while(c, node); break;
        case N_FOR: compile_for(c, node); break;
        case N_RETURN:
            if (node->as.ret.value) compile_expr(c, node->as.ret.value);
            else emit(c, OP_NIL, 0, 0, node->line);
            emit(c, OP_RETURN, 0, 0, node->line);
            break;
        case N_BREAK: compile_break(c, node->line); break;
        case N_CONTINUE: compile_continue(c, node->line); break;
        case N_BLOCK: {
            begin_scope(c);
            for (int i = 0; i < node->as.block.count; i++) compile_stmt(c, node->as.block.stmts[i]);
            end_scope(c, node->line);
            break;
        }
        case N_EXPR:
            compile_expr(c, node->as.expr_stmt.expr);
            emit(c, OP_POP, 0, 0, node->line);
            break;
        case N_PASS: break;
        case N_IMPORT:
            for (int i = 0; i < node->as.import.count; i++) compile_stmt(c, node->as.import.stmts[i]);
            break;
        default:
            compile_error(c, node->line, "statement is not supported here");
            break;
    }
}

static ObjFunction* compile_function(Compiler* enclosing, ObjString* name,
                                     int arity, Node* body, ObjString** params) {
    ObjFunction* function = isk_function_new(enclosing->vm, name);
    function->arity = arity;
    Compiler c;
    memset(&c, 0, sizeof(c));
    c.enclosing = enclosing;
    c.vm = enclosing->vm;
    c.function = function;
    c.is_script = false;
    c.scope_depth = 1;
    c.local_count = 1;
    c.locals[0].name = NULL;
    c.locals[0].depth = 0;
    c.locals[0].captured = false;
    c.loop = NULL;
    c.failed = enclosing->failed;
    for (int i = 0; i < arity; i++) declare_local(&c, params[i], body ? body->line : 0);
    if (body && body->type == N_BLOCK) {
        for (int i = 0; i < body->as.block.count; i++) compile_stmt(&c, body->as.block.stmts[i]);
    } else if (body) {
        compile_stmt(&c, body);
    }
    int line = body ? body->line : 0;
    emit(&c, OP_NIL, 0, 0, line);
    emit(&c, OP_RETURN, 0, 0, line);
    function->upvalue_count = c.upvalue_count;
    for (int i = 0; i < c.upvalue_count; i++) {
        function->upvalue_is_local[i] = c.upvalues[i].is_local ? 1 : 0;
        function->upvalue_index[i] = c.upvalues[i].index;
    }
    return function;
}

ObjFunction* isk_compile(VM* vm, Node* program, bool* ok) {
    bool was_enabled = vm->gc_enabled;
    vm->gc_enabled = false;
    bool failed = false;
    Compiler c;
    memset(&c, 0, sizeof(c));
    c.vm = vm;
    c.is_script = true;
    c.scope_depth = 0;
    c.local_count = 1;
    c.locals[0].name = NULL;
    c.locals[0].depth = 0;
    c.failed = &failed;
    ObjString* name = isk_string_new(vm, "<script>", 8);
    ObjFunction* script = isk_function_new(vm, name);
    c.function = script;
    for (int i = 0; i < program->as.block.count; i++)
        compile_stmt(&c, program->as.block.stmts[i]);
    emit(&c, OP_NIL, 0, 0, 1);
    emit(&c, OP_RETURN, 0, 0, 1);
    *ok = !failed;
    vm->gc_enabled = was_enabled;
    return script;
}
