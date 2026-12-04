#include "value.h"
#include "opcodes.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <inttypes.h>

void isk_vm_push(VM* vm, Value value) {
    if (vm->stack_top >= vm->stack + ISK_STACK_MAX) {
        vm->has_error = true;
        snprintf(vm->error, sizeof(vm->error), "stack overflow");
        return;
    }
    *vm->stack_top++ = value;
}

Value isk_vm_pop(VM* vm) {
    return *--vm->stack_top;
}

Value isk_vm_peek(VM* vm, int distance) {
    return vm->stack_top[-1 - distance];
}

bool isk_vm_runtime_error(VM* vm, const char* fmt, ...) {
    if (vm->has_error) return false;
    vm->has_error = true;
    va_list args;
    va_start(args, fmt);
    vsnprintf(vm->error, sizeof(vm->error), fmt, args);
    va_end(args);
    return false;
}

void isk_define_global(VM* vm, const char* name, Value value) {
    ObjString* key = isk_string_new(vm, name, (int)strlen(name));
    isk_vm_push(vm, ISK_OBJ(key));
    isk_vm_push(vm, value);
    isk_map_set(vm, vm->globals, ISK_OBJ(key), value);
    isk_vm_pop(vm);
    isk_vm_pop(vm);
}

bool isk_vm_get_global(VM* vm, const char* name, Value* out) {
    ObjString* key = isk_string_new(vm, name, (int)strlen(name));
    isk_vm_push(vm, ISK_OBJ(key));
    bool found = isk_map_get(vm->globals, ISK_OBJ(key), out);
    isk_vm_pop(vm);
    return found;
}

void isk_define_native(VM* vm, const char* name, NativeFn fn, int arity) {
    ObjNative* native = isk_native_new(vm, name, fn, arity);
    isk_vm_push(vm, ISK_OBJ(native));
    isk_define_global(vm, name, ISK_OBJ(native));
    isk_vm_pop(vm);
}

void isk_vm_init(VM* vm) {
    memset(vm, 0, sizeof(VM));
    vm->stack_top = vm->stack;
    vm->gc_enabled = false;
    vm->next_gc = 1u << 20;
    vm->globals = isk_map_new(vm);
    isk_install_builtins(vm);
    isk_install_gfx(vm);
    vm->gc_enabled = true;
}

void isk_vm_free(VM* vm) {
    isk_free_objects(vm);
    vm->stack_top = vm->stack;
    vm->frame_count = 0;
    vm->globals = NULL;
    vm->open_upvalues = NULL;
}

static ObjUpvalue* capture_upvalue(VM* vm, Value* local) {
    ObjUpvalue* previous = NULL;
    ObjUpvalue* upvalue = vm->open_upvalues;
    while (upvalue && upvalue->location > local) {
        previous = upvalue;
        upvalue = upvalue->next;
    }
    if (upvalue && upvalue->location == local) return upvalue;
    ObjUpvalue* created = (ObjUpvalue*)isk_realloc(vm, NULL, 0, sizeof(ObjUpvalue));
    created->obj.type = OBJ_UPVALUE;
    created->obj.marked = false;
    created->obj.next = vm->objects;
    vm->objects = (Obj*)created;
    created->location = local;
    created->closed = ISK_NIL;
    created->next = upvalue;
    if (previous) previous->next = created;
    else vm->open_upvalues = created;
    return created;
}

static void close_upvalues(VM* vm, Value* last) {
    while (vm->open_upvalues && vm->open_upvalues->location >= last) {
        ObjUpvalue* upvalue = vm->open_upvalues;
        upvalue->closed = *upvalue->location;
        upvalue->location = &upvalue->closed;
        vm->open_upvalues = upvalue->next;
    }
}

static bool as_index(Value value, int64_t* out) {
    if (value.type == VAL_INT) { *out = value.as.integer; return true; }
    if (value.type == VAL_FLOAT) {
        double d = value.as.floating;
        if (d == floor(d) && d >= -9.2e18 && d <= 9.2e18) {
            *out = (int64_t)d;
            return true;
        }
    }
    return false;
}

static bool numeric_pair(Value a, Value b, double* x, double* y) {
    if (!ISK_IS_NUM(a) || !ISK_IS_NUM(b)) return false;
    *x = ISK_IS_INT(a) ? (double)ISK_AS_INT(a) : ISK_AS_FLOAT(a);
    *y = ISK_IS_INT(b) ? (double)ISK_AS_INT(b) : ISK_AS_FLOAT(b);
    return true;
}

static bool value_compare(VM* vm, Value a, Value b, int* out, int depth) {
    if (depth > 100) { isk_vm_runtime_error(vm, "comparison nested too deeply"); return false; }
    if (ISK_IS_NUM(a) && ISK_IS_NUM(b)) {
        if (ISK_IS_INT(a) && ISK_IS_INT(b)) {
            int64_t x = ISK_AS_INT(a), y = ISK_AS_INT(b);
            *out = x < y ? -1 : (x > y ? 1 : 0);
            return true;
        }
        double x = ISK_IS_INT(a) ? (double)ISK_AS_INT(a) : ISK_AS_FLOAT(a);
        double y = ISK_IS_INT(b) ? (double)ISK_AS_INT(b) : ISK_AS_FLOAT(b);
        *out = x < y ? -1 : (x > y ? 1 : 0);
        return true;
    }
    if (a.type == VAL_OBJ && b.type == VAL_OBJ) {
        Obj* oa = ISK_AS_OBJ(a);
        Obj* ob = ISK_AS_OBJ(b);
        if (oa->type == OBJ_STRING && ob->type == OBJ_STRING) {
            ObjString* sa = (ObjString*)oa;
            ObjString* sb = (ObjString*)ob;
            int len = sa->length < sb->length ? sa->length : sb->length;
            int cmp = memcmp(sa->chars, sb->chars, (size_t)len);
            if (cmp == 0) cmp = sa->length < sb->length ? -1 : (sa->length > sb->length ? 1 : 0);
            *out = cmp < 0 ? -1 : (cmp > 0 ? 1 : 0);
            return true;
        }
        if (oa->type == OBJ_LIST && ob->type == OBJ_LIST) {
            ObjList* la = (ObjList*)oa;
            ObjList* lb = (ObjList*)ob;
            int n = la->count < lb->count ? la->count : lb->count;
            for (int i = 0; i < n; i++) {
                int cmp = 0;
                if (!value_compare(vm, la->items[i], lb->items[i], &cmp, depth + 1)) return false;
                if (cmp != 0) { *out = cmp; return true; }
            }
            *out = la->count < lb->count ? -1 : (la->count > lb->count ? 1 : 0);
            return true;
        }
    }
    isk_vm_runtime_error(vm, "cannot compare %s and %s", isk_type_name(a), isk_type_name(b));
    return false;
}

static void print_trace(VM* vm) {
    fprintf(stderr, "Runtime error: %s\n", vm->error);
    for (int i = vm->frame_count - 1; i >= 0; i--) {
        CallFrame* frame = &vm->frames[i];
        ObjFunction* fn = frame->closure->function;
        int line = 0;
        if (frame->ip > 0 && frame->ip - 1 < fn->chunk.count)
            line = fn->chunk.code[frame->ip - 1].line;
        fprintf(stderr, "  at %s (line %d)\n", fn->name ? fn->name->chars : "<script>", line);
    }
}

static bool run_binary(VM* vm, OpCode op, int line) {
    (void)line;
    Value a = isk_vm_peek(vm, 1);
    Value b = isk_vm_peek(vm, 0);
    Value result = ISK_NIL;

    switch (op) {
        case OP_ADD:
            if (ISK_IS_INT(a) && ISK_IS_INT(b)) {
                result = ISK_INT((int64_t)((uint64_t)ISK_AS_INT(a) + (uint64_t)ISK_AS_INT(b)));
            } else if (ISK_IS_NUM(a) && ISK_IS_NUM(b)) {
                double x, y; numeric_pair(a, b, &x, &y);
                result = ISK_FLOAT(x + y);
            } else if (a.type == VAL_OBJ && b.type == VAL_OBJ &&
                       ISK_AS_OBJ(a)->type == OBJ_STRING && ISK_AS_OBJ(b)->type == OBJ_STRING) {
                ObjString* sa = ISK_AS_STRING(a);
                ObjString* sb = ISK_AS_STRING(b);
                StringBuilder sbld;
                isk_sb_init(&sbld);
                isk_sb_append(&sbld, sa->chars, sa->length);
                isk_sb_append(&sbld, sb->chars, sb->length);
                int len;
                char* chars = isk_sb_take(&sbld, &len);
                result = ISK_OBJ(isk_string_take(vm, chars, len));
            } else if (a.type == VAL_OBJ && b.type == VAL_OBJ &&
                       ISK_AS_OBJ(a)->type == OBJ_LIST && ISK_AS_OBJ(b)->type == OBJ_LIST) {
                ObjList* la = ISK_AS_LIST(a);
                ObjList* lb = ISK_AS_LIST(b);
                ObjList* list = isk_list_new(vm);
                isk_vm_push(vm, ISK_OBJ(list));
                for (int i = 0; i < la->count; i++) isk_list_push(vm, list, la->items[i]);
                for (int i = 0; i < lb->count; i++) isk_list_push(vm, list, lb->items[i]);
                result = isk_vm_peek(vm, 0);
                isk_vm_pop(vm);
            } else {
                isk_vm_runtime_error(vm, "cannot add %s and %s", isk_type_name(a), isk_type_name(b));
                return false;
            }
            break;
        case OP_SUB: {
            double x, y;
            if (!numeric_pair(a, b, &x, &y)) {
                isk_vm_runtime_error(vm, "cannot subtract %s and %s", isk_type_name(a), isk_type_name(b));
                return false;
            }
            if (ISK_IS_INT(a) && ISK_IS_INT(b)) result = ISK_INT((int64_t)((uint64_t)ISK_AS_INT(a) - (uint64_t)ISK_AS_INT(b)));
            else result = ISK_FLOAT(x - y);
            break;
        }
        case OP_MUL: {
            if (ISK_IS_INT(a) && ISK_IS_INT(b)) {
                result = ISK_INT((int64_t)((uint64_t)ISK_AS_INT(a) * (uint64_t)ISK_AS_INT(b)));
            } else if (ISK_IS_NUM(a) && ISK_IS_NUM(b)) {
                double x, y; numeric_pair(a, b, &x, &y);
                result = ISK_FLOAT(x * y);
            } else if (a.type == VAL_OBJ && ISK_AS_OBJ(a)->type == OBJ_STRING && ISK_IS_INT(b)) {
                ObjString* s = ISK_AS_STRING(a);
                int64_t count = ISK_AS_INT(b);
                if (count < 0) count = 0;
                StringBuilder sbld;
                isk_sb_init(&sbld);
                for (int64_t i = 0; i < count; i++) isk_sb_append(&sbld, s->chars, s->length);
                int len; char* chars = isk_sb_take(&sbld, &len);
                result = ISK_OBJ(isk_string_take(vm, chars, len));
            } else if (b.type == VAL_OBJ && ISK_AS_OBJ(b)->type == OBJ_STRING && ISK_IS_INT(a)) {
                ObjString* s = ISK_AS_STRING(b);
                int64_t count = ISK_AS_INT(a);
                if (count < 0) count = 0;
                StringBuilder sbld;
                isk_sb_init(&sbld);
                for (int64_t i = 0; i < count; i++) isk_sb_append(&sbld, s->chars, s->length);
                int len; char* chars = isk_sb_take(&sbld, &len);
                result = ISK_OBJ(isk_string_take(vm, chars, len));
            } else if (a.type == VAL_OBJ && ISK_AS_OBJ(a)->type == OBJ_LIST && ISK_IS_INT(b)) {
                ObjList* src = ISK_AS_LIST(a);
                int64_t count = ISK_AS_INT(b);
                ObjList* list = isk_list_new(vm);
                isk_vm_push(vm, ISK_OBJ(list));
                for (int64_t n = 0; n < count; n++)
                    for (int i = 0; i < src->count; i++) isk_list_push(vm, list, src->items[i]);
                result = isk_vm_peek(vm, 0);
                isk_vm_pop(vm);
            } else {
                isk_vm_runtime_error(vm, "cannot multiply %s and %s", isk_type_name(a), isk_type_name(b));
                return false;
            }
            break;
        }
        case OP_DIV: {
            double x, y;
            if (!numeric_pair(a, b, &x, &y)) {
                isk_vm_runtime_error(vm, "cannot divide %s by %s", isk_type_name(a), isk_type_name(b));
                return false;
            }
            if (y == 0.0) { isk_vm_runtime_error(vm, "division by zero"); return false; }
            result = ISK_FLOAT(x / y);
            break;
        }
        case OP_FLOORDIV: {
            if (ISK_IS_INT(a) && ISK_IS_INT(b)) {
                int64_t x = ISK_AS_INT(a), y = ISK_AS_INT(b);
                if (y == 0) { isk_vm_runtime_error(vm, "division by zero"); return false; }
                int64_t q = x / y;
                int64_t r = x % y;
                if (r != 0 && ((r < 0) != (y < 0))) q--;
                result = ISK_INT(q);
            } else {
                double x, y;
                if (!numeric_pair(a, b, &x, &y)) {
                    isk_vm_runtime_error(vm, "cannot floor-divide %s by %s", isk_type_name(a), isk_type_name(b));
                    return false;
                }
                if (y == 0.0) { isk_vm_runtime_error(vm, "division by zero"); return false; }
                result = ISK_FLOAT(floor(x / y));
            }
            break;
        }
        case OP_MOD: {
            if (ISK_IS_INT(a) && ISK_IS_INT(b)) {
                int64_t x = ISK_AS_INT(a), y = ISK_AS_INT(b);
                if (y == 0) { isk_vm_runtime_error(vm, "modulo by zero"); return false; }
                int64_t r = x % y;
                if (r != 0 && ((r < 0) != (y < 0))) r += y;
                result = ISK_INT(r);
            } else {
                double x, y;
                if (!numeric_pair(a, b, &x, &y)) {
                    isk_vm_runtime_error(vm, "cannot modulo %s by %s", isk_type_name(a), isk_type_name(b));
                    return false;
                }
                if (y == 0.0) { isk_vm_runtime_error(vm, "modulo by zero"); return false; }
                double r = fmod(x, y);
                if (r != 0.0 && ((r < 0) != (y < 0))) r += y;
                result = ISK_FLOAT(r);
            }
            break;
        }
        case OP_POW: {
            if (ISK_IS_INT(a) && ISK_IS_INT(b) && ISK_AS_INT(b) >= 0) {
                uint64_t base = (uint64_t)ISK_AS_INT(a);
                uint64_t exp = (uint64_t)ISK_AS_INT(b);
                uint64_t out = 1;
                while (exp) {
                    if (exp & 1) out *= base;
                    base *= base;
                    exp >>= 1;
                }
                result = ISK_INT((int64_t)out);
            } else {
                double x, y;
                if (!numeric_pair(a, b, &x, &y)) {
                    isk_vm_runtime_error(vm, "cannot exponentiate %s and %s", isk_type_name(a), isk_type_name(b));
                    return false;
                }
                result = ISK_FLOAT(pow(x, y));
            }
            break;
        }
        case OP_EQ: result = ISK_BOOL(isk_values_equal(a, b)); break;
        case OP_NEQ: result = ISK_BOOL(!isk_values_equal(a, b)); break;
        case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
            int cmp = 0;
            if (!value_compare(vm, a, b, &cmp, 0)) return false;
            if (op == OP_LT) result = ISK_BOOL(cmp < 0);
            else if (op == OP_LE) result = ISK_BOOL(cmp <= 0);
            else if (op == OP_GT) result = ISK_BOOL(cmp > 0);
            else result = ISK_BOOL(cmp >= 0);
            break;
        }
        case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR: {
            if (!ISK_IS_INT(a) || !ISK_IS_INT(b)) {
                isk_vm_runtime_error(vm, "bitwise operators need integers");
                return false;
            }
            int64_t x = ISK_AS_INT(a), y = ISK_AS_INT(b);
            if (op == OP_BAND) result = ISK_INT(x & y);
            else if (op == OP_BOR) result = ISK_INT(x | y);
            else if (op == OP_BXOR) result = ISK_INT(x ^ y);
            else if (op == OP_SHL) {
                if (y < 0 || y > 63) { isk_vm_runtime_error(vm, "shift count out of range"); return false; }
                result = ISK_INT((int64_t)((uint64_t)x << y));
            } else {
                if (y < 0 || y > 63) { isk_vm_runtime_error(vm, "shift count out of range"); return false; }
                result = ISK_INT(x >> y);
            }
            break;
        }
        default: break;
    }
    vm->stack_top -= 2;
    isk_vm_push(vm, result);
    return true;
}

bool isk_vm_run(VM* vm, ObjFunction* script) {
    vm->stack_top = vm->stack;
    vm->frame_count = 0;
    vm->has_error = false;
    vm->error[0] = '\0';
    vm->open_upvalues = NULL;
    vm->gc_enabled = false;
    ObjClosure* closure = isk_closure_new(vm, script);
    isk_vm_push(vm, ISK_OBJ(closure));
    CallFrame* frame = &vm->frames[vm->frame_count++];
    frame->closure = closure;
    frame->ip = 0;
    frame->slots = vm->stack;
    vm->gc_enabled = true;

    for (;;) {
        frame = &vm->frames[vm->frame_count - 1];
        Instruction instr = frame->closure->function->chunk.code[frame->ip++];
        switch ((OpCode)instr.op) {
            case OP_CONST:
                isk_vm_push(vm, frame->closure->function->chunk.constants[instr.a]);
                break;
            case OP_NIL: isk_vm_push(vm, ISK_NIL); break;
            case OP_TRUE: isk_vm_push(vm, ISK_BOOL(true)); break;
            case OP_FALSE: isk_vm_push(vm, ISK_BOOL(false)); break;
            case OP_POP: if (vm->stack_top > vm->stack) vm->stack_top--; break;
            case OP_DUP: isk_vm_push(vm, isk_vm_peek(vm, 0)); break;
            case OP_DUP2: {
                Value a = isk_vm_peek(vm, 1);
                Value b = isk_vm_peek(vm, 0);
                isk_vm_push(vm, a);
                isk_vm_push(vm, b);
                break;
            }
            case OP_GET_LOCAL: isk_vm_push(vm, frame->slots[instr.a]); break;
            case OP_SET_LOCAL: frame->slots[instr.a] = isk_vm_peek(vm, 0); break;
            case OP_GET_GLOBAL: {
                Value name = frame->closure->function->chunk.constants[instr.a];
                Value value;
                if (!isk_map_get(vm->globals, name, &value)) {
                    isk_vm_runtime_error(vm, "undefined variable '%s'", ISK_AS_STRING(name)->chars);
                    break;
                }
                isk_vm_push(vm, value);
                break;
            }
            case OP_DEFINE_GLOBAL: {
                Value name = frame->closure->function->chunk.constants[instr.a];
                Value value = isk_vm_peek(vm, 0);
                if (!isk_map_set(vm, vm->globals, name, value)) {
                    isk_vm_runtime_error(vm, "invalid global name");
                    break;
                }
                vm->stack_top--;
                break;
            }
            case OP_SET_GLOBAL: {
                Value name = frame->closure->function->chunk.constants[instr.a];
                Value old;
                if (!isk_map_get(vm->globals, name, &old)) {
                    isk_vm_runtime_error(vm, "undefined variable '%s'", ISK_AS_STRING(name)->chars);
                    break;
                }
                Value value = isk_vm_peek(vm, 0);
                isk_map_set(vm, vm->globals, name, value);
                break;
            }
            case OP_GET_UPVAL:
                isk_vm_push(vm, *frame->closure->upvalues[instr.a]->location);
                break;
            case OP_SET_UPVAL:
                *frame->closure->upvalues[instr.a]->location = isk_vm_peek(vm, 0);
                break;
            case OP_GET_INDEX: {
                Value object = isk_vm_peek(vm, 1);
                Value index = isk_vm_peek(vm, 0);
                Value result = ISK_NIL;
                if (object.type == VAL_OBJ && ISK_AS_OBJ(object)->type == OBJ_MAP) {
                    if (!isk_map_get(ISK_AS_MAP(object), index, &result)) {
                        isk_vm_runtime_error(vm, "key not found in map");
                        break;
                    }
                } else if (object.type == VAL_OBJ && ISK_AS_OBJ(object)->type == OBJ_LIST) {
                    int64_t i;
                    if (!as_index(index, &i)) { isk_vm_runtime_error(vm, "list index must be an integer"); break; }
                    if (!isk_list_get(ISK_AS_LIST(object), i, &result)) {
                        isk_vm_runtime_error(vm, "list index out of range");
                        break;
                    }
                } else if (object.type == VAL_OBJ && ISK_AS_OBJ(object)->type == OBJ_STRING) {
                    int64_t i;
                    if (!as_index(index, &i)) { isk_vm_runtime_error(vm, "string index must be an integer"); break; }
                    ObjString* s = ISK_AS_STRING(object);
                    if (i < 0) i += s->length;
                    if (i < 0 || i >= s->length) { isk_vm_runtime_error(vm, "string index out of range"); break; }
                    result = ISK_OBJ(isk_string_new(vm, &s->chars[i], 1));
                } else if (object.type == VAL_OBJ && ISK_AS_OBJ(object)->type == OBJ_RANGE) {
                    int64_t i;
                    if (!as_index(index, &i)) { isk_vm_runtime_error(vm, "range index must be an integer"); break; }
                    ObjRange* r = (ObjRange*)ISK_AS_OBJ(object);
                    int64_t count = r->step > 0 ? (r->stop - r->start + r->step - 1) / r->step
                                                : (r->start - r->stop - r->step - 1) / (-r->step);
                    if (count < 0) count = 0;
                    if (i < 0) i += count;
                    if (i < 0 || i >= count) { isk_vm_runtime_error(vm, "range index out of range"); break; }
                    result = ISK_INT(r->start + i * r->step);
                } else {
                    isk_vm_runtime_error(vm, "%s is not indexable", isk_type_name(object));
                    break;
                }
                vm->stack_top -= 2;
                isk_vm_push(vm, result);
                break;
            }
            case OP_SET_INDEX: {
                Value object = isk_vm_peek(vm, 2);
                Value index = isk_vm_peek(vm, 1);
                Value value = isk_vm_peek(vm, 0);
                if (object.type == VAL_OBJ && ISK_AS_OBJ(object)->type == OBJ_MAP) {
                    if (!isk_map_set(vm, ISK_AS_MAP(object), index, value)) {
                        isk_vm_runtime_error(vm, "map keys must be nil, bool, int, float or string");
                        break;
                    }
                } else if (object.type == VAL_OBJ && ISK_AS_OBJ(object)->type == OBJ_LIST) {
                    int64_t i;
                    if (!as_index(index, &i)) { isk_vm_runtime_error(vm, "list index must be an integer"); break; }
                    ObjList* list = ISK_AS_LIST(object);
                    if (i < 0) i += list->count;
                    if (i < 0 || i >= list->count) { isk_vm_runtime_error(vm, "list index out of range"); break; }
                    list->items[i] = value;
                } else {
                    isk_vm_runtime_error(vm, "%s does not support item assignment", isk_type_name(object));
                    break;
                }
                vm->stack_top -= 3;
                isk_vm_push(vm, value);
                break;
            }
            case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_FLOORDIV:
            case OP_MOD: case OP_POW: case OP_EQ: case OP_NEQ: case OP_LT:
            case OP_LE: case OP_GT: case OP_GE: case OP_BAND: case OP_BOR:
            case OP_BXOR: case OP_SHL: case OP_SHR:
                if (!run_binary(vm, (OpCode)instr.op, instr.line)) break;
                break;
            case OP_NEG: {
                Value value = isk_vm_peek(vm, 0);
                if (ISK_IS_INT(value)) value = ISK_INT((int64_t)(0 - (uint64_t)ISK_AS_INT(value)));
                else if (ISK_IS_FLOAT(value)) value = ISK_FLOAT(-ISK_AS_FLOAT(value));
                else { isk_vm_runtime_error(vm, "cannot negate %s", isk_type_name(value)); break; }
                vm->stack_top[-1] = value;
                break;
            }
            case OP_NOT: vm->stack_top[-1] = ISK_BOOL(!isk_is_truthy(vm->stack_top[-1])); break;
            case OP_BNOT: {
                Value value = isk_vm_peek(vm, 0);
                if (!ISK_IS_INT(value)) { isk_vm_runtime_error(vm, "bitwise not needs an integer"); break; }
                vm->stack_top[-1] = ISK_INT(~ISK_AS_INT(value));
                break;
            }
            case OP_JUMP: frame->ip += instr.a; break;
            case OP_JUMP_IF_FALSE:
                if (!isk_is_truthy(isk_vm_peek(vm, 0))) frame->ip += instr.a;
                break;
            case OP_JUMP_IF_TRUE:
                if (isk_is_truthy(isk_vm_peek(vm, 0))) frame->ip += instr.a;
                break;
            case OP_CALL: {
                int argc = instr.a;
                Value callee = vm->stack_top[-argc - 1];
                if (callee.type == VAL_OBJ && ISK_AS_OBJ(callee)->type == OBJ_CLOSURE) {
                    ObjClosure* cl = ISK_AS_CLOSURE(callee);
                    if (argc != cl->function->arity) {
                        isk_vm_runtime_error(vm, "function '%s' expects %d arguments, got %d",
                            cl->function->name ? cl->function->name->chars : "?", cl->function->arity, argc);
                        break;
                    }
                    if (vm->frame_count >= ISK_MAX_FRAMES) {
                        isk_vm_runtime_error(vm, "call stack overflow");
                        break;
                    }
                    if (vm->stack_top - vm->stack + ISK_MAX_LOCALS >= ISK_STACK_MAX) {
                        isk_vm_runtime_error(vm, "value stack overflow");
                        break;
                    }
                    CallFrame* new_frame = &vm->frames[vm->frame_count++];
                    new_frame->closure = cl;
                    new_frame->ip = 0;
                    new_frame->slots = vm->stack_top - argc - 1;
                } else if (callee.type == VAL_OBJ && ISK_AS_OBJ(callee)->type == OBJ_NATIVE) {
                    ObjNative* native = ISK_AS_NATIVE(callee);
                    if (native->arity >= 0 && argc != native->arity) {
                        isk_vm_runtime_error(vm, "%s() expects %d arguments, got %d",
                            native->name, native->arity, argc);
                        break;
                    }
                    Value result = ISK_NIL;
                    if (!native->fn(vm, argc, vm->stack_top - argc, &result)) {
                        if (!vm->has_error) isk_vm_runtime_error(vm, "native function failed");
                        break;
                    }
                    vm->stack_top -= argc + 1;
                    isk_vm_push(vm, result);
                } else {
                    isk_vm_runtime_error(vm, "%s is not callable", isk_type_name(callee));
                    break;
                }
                break;
            }
            case OP_CLOSURE: {
                ObjFunction* function = (ObjFunction*)ISK_AS_OBJ(
                    frame->closure->function->chunk.constants[instr.a]);
                ObjClosure* closure = isk_closure_new(vm, function);
                isk_vm_push(vm, ISK_OBJ(closure));
                for (int i = 0; i < function->upvalue_count; i++) {
                    if (function->upvalue_is_local[i]) {
                        closure->upvalues[i] = capture_upvalue(vm, frame->slots + function->upvalue_index[i]);
                    } else {
                        closure->upvalues[i] = frame->closure->upvalues[function->upvalue_index[i]];
                    }
                }
                break;
            }
            case OP_RETURN: {
                Value* return_slots = frame->slots;
                Value result = isk_vm_pop(vm);
                close_upvalues(vm, return_slots);
                vm->frame_count--;
                if (vm->frame_count == 0) {
                    vm->stack_top = vm->stack;
                    isk_vm_push(vm, result);
                    return true;
                }
                vm->stack_top = return_slots;
                isk_vm_push(vm, result);
                break;
            }
            case OP_BUILD_LIST: {
                int count = instr.a;
                ObjList* list = isk_list_new(vm);
                isk_vm_push(vm, ISK_OBJ(list));
                Value* first = vm->stack_top - count - 1;
                for (int i = 0; i < count; i++) isk_list_push(vm, list, first[i]);
                Value result = isk_vm_peek(vm, 0);
                vm->stack_top -= count + 1;
                isk_vm_push(vm, result);
                break;
            }
            case OP_BUILD_MAP: {
                int count = instr.a;
                ObjMap* map = isk_map_new(vm);
                isk_vm_push(vm, ISK_OBJ(map));
                Value* first = vm->stack_top - count * 2 - 1;
                for (int i = 0; i < count; i++) {
                    if (!isk_map_set(vm, map, first[i * 2], first[i * 2 + 1])) {
                        isk_vm_runtime_error(vm, "map keys must be nil, bool, int, float or string");
                        break;
                    }
                }
                if (vm->has_error) break;
                Value result = isk_vm_peek(vm, 0);
                vm->stack_top -= count * 2 + 1;
                isk_vm_push(vm, result);
                break;
            }
            case OP_ITER_NEW: {
                Value iterable = isk_vm_peek(vm, 0);
                ObjIterator* it = isk_iterator_new(vm, iterable);
                if (!it) {
                    isk_vm_runtime_error(vm, "%s is not iterable", isk_type_name(iterable));
                    break;
                }
                vm->stack_top[-1] = ISK_OBJ(it);
                break;
            }
            case OP_ITER_NEXT: {
                ObjIterator* it = (ObjIterator*)ISK_AS_OBJ(isk_vm_peek(vm, 0));
                Value value;
                if (!isk_iterator_next(vm, it, &value)) {
                    vm->stack_top--;
                    frame->ip += instr.a;
                } else {
                    isk_vm_push(vm, value);
                }
                break;
            }
            case OP_CLOSE_UPVALUE:
                close_upvalues(vm, vm->stack_top - 1);
                vm->stack_top--;
                break;
            case OP_TO_STR: {
                Value value = isk_vm_peek(vm, 0);
                vm->stack_top[-1] = ISK_OBJ(isk_value_to_string(vm, value));
                break;
            }
        }
        if (vm->has_error) {
            print_trace(vm);
            return false;
        }
    }
}
