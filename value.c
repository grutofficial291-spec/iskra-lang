#include "value.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <inttypes.h>

/* ---------------- memory ---------------- */

void* isk_realloc(VM* vm, void* ptr, size_t old_size, size_t new_size) {
    if (new_size == 0) {
        free(ptr);
        if (vm->bytes_allocated >= old_size) vm->bytes_allocated -= old_size;
        else vm->bytes_allocated = 0;
        return NULL;
    }
    if (new_size > old_size && vm->gc_enabled &&
        vm->bytes_allocated + (new_size - old_size) > vm->next_gc) {
        isk_gc(vm);
    }
    void* result = realloc(ptr, new_size);
    if (!result) {
        fprintf(stderr, "iskra: out of memory\n");
        exit(70);
    }
    if (new_size >= old_size) vm->bytes_allocated += new_size - old_size;
    else vm->bytes_allocated -= old_size - new_size;
    return result;
}

static void gray_push(VM* vm, Obj* obj) {
    if (vm->gray_count >= vm->gray_capacity) {
        vm->gray_capacity = vm->gray_capacity < 8 ? 8 : vm->gray_capacity * 2;
        vm->gray = (Obj**)realloc(vm->gray, sizeof(Obj*) * vm->gray_capacity);
        if (!vm->gray) { fprintf(stderr, "iskra: out of memory\n"); exit(70); }
    }
    vm->gray[vm->gray_count++] = obj;
}

void isk_mark_object(VM* vm, Obj* obj) {
    if (!obj || obj->marked) return;
    obj->marked = true;
    gray_push(vm, obj);
}

void isk_mark_value(VM* vm, Value value) {
    if (ISK_IS_OBJ(value)) isk_mark_object(vm, ISK_AS_OBJ(value));
}

static void blacken(VM* vm, Obj* obj) {
    switch (obj->type) {
        case OBJ_STRING: break;
        case OBJ_LIST: {
            ObjList* list = (ObjList*)obj;
            for (int i = 0; i < list->count; i++) isk_mark_value(vm, list->items[i]);
            break;
        }
        case OBJ_MAP: {
            ObjMap* map = (ObjMap*)obj;
            for (int i = 0; i < map->count; i++) {
                if (map->entries[i].used) {
                    isk_mark_value(vm, map->entries[i].key);
                    isk_mark_value(vm, map->entries[i].value);
                }
            }
            break;
        }
        case OBJ_FUNCTION: {
            ObjFunction* fn = (ObjFunction*)obj;
            isk_mark_object(vm, (Obj*)fn->name);
            for (int i = 0; i < fn->chunk.const_count; i++)
                isk_mark_value(vm, fn->chunk.constants[i]);
            break;
        }
        case OBJ_CLOSURE: {
            ObjClosure* cl = (ObjClosure*)obj;
            isk_mark_object(vm, (Obj*)cl->function);
            for (int i = 0; i < cl->upvalue_count; i++)
                isk_mark_object(vm, (Obj*)cl->upvalues[i]);
            break;
        }
        case OBJ_NATIVE: break;
        case OBJ_UPVALUE: {
            ObjUpvalue* up = (ObjUpvalue*)obj;
            isk_mark_value(vm, up->closed);
            break;
        }
        case OBJ_ITERATOR: {
            ObjIterator* it = (ObjIterator*)obj;
            isk_mark_value(vm, it->source);
            break;
        }
        case OBJ_RANGE: break;
    }
}

static void mark_roots(VM* vm) {
    for (Value* slot = vm->stack; slot < vm->stack_top; slot++) isk_mark_value(vm, *slot);
    for (int i = 0; i < vm->frame_count; i++)
        isk_mark_object(vm, (Obj*)vm->frames[i].closure);
    for (ObjUpvalue* up = vm->open_upvalues; up; up = up->next)
        isk_mark_object(vm, (Obj*)up);
    isk_mark_object(vm, (Obj*)vm->globals);
}

static void trace_references(VM* vm) {
    while (vm->gray_count > 0) {
        Obj* obj = vm->gray[--vm->gray_count];
        blacken(vm, obj);
    }
}

static void free_object(VM* vm, Obj* obj) {
    switch (obj->type) {
        case OBJ_STRING: {
            ObjString* s = (ObjString*)obj;
            isk_realloc(vm, s->chars, (size_t)s->length + 1, 0);
            isk_realloc(vm, s, sizeof(ObjString), 0);
            break;
        }
        case OBJ_LIST: {
            ObjList* l = (ObjList*)obj;
            isk_realloc(vm, l->items, sizeof(Value) * l->capacity, 0);
            isk_realloc(vm, l, sizeof(ObjList), 0);
            break;
        }
        case OBJ_MAP: {
            ObjMap* m = (ObjMap*)obj;
            isk_realloc(vm, m->entries, sizeof(MapEntry) * m->capacity, 0);
            isk_realloc(vm, m->index, sizeof(int) * m->index_capacity, 0);
            isk_realloc(vm, m, sizeof(ObjMap), 0);
            break;
        }
        case OBJ_FUNCTION: {
            ObjFunction* f = (ObjFunction*)obj;
            isk_realloc(vm, f->chunk.code, sizeof(Instruction) * f->chunk.capacity, 0);
            isk_realloc(vm, f->chunk.constants, sizeof(Value) * f->chunk.const_capacity, 0);
            isk_realloc(vm, f, sizeof(ObjFunction), 0);
            break;
        }
        case OBJ_CLOSURE: {
            ObjClosure* c = (ObjClosure*)obj;
            isk_realloc(vm, c->upvalues, sizeof(ObjUpvalue*) * c->upvalue_count, 0);
            isk_realloc(vm, c, sizeof(ObjClosure), 0);
            break;
        }
        case OBJ_NATIVE: isk_realloc(vm, obj, sizeof(ObjNative), 0); break;
        case OBJ_UPVALUE: isk_realloc(vm, obj, sizeof(ObjUpvalue), 0); break;
        case OBJ_ITERATOR: isk_realloc(vm, obj, sizeof(ObjIterator), 0); break;
        case OBJ_RANGE: isk_realloc(vm, obj, sizeof(ObjRange), 0); break;
    }
}

static void sweep(VM* vm) {
    Obj* previous = NULL;
    Obj* object = vm->objects;
    while (object) {
        if (object->marked) {
            object->marked = false;
            previous = object;
            object = object->next;
        } else {
            Obj* unreached = object;
            object = object->next;
            if (previous) previous->next = object;
            else vm->objects = object;
            free_object(vm, unreached);
        }
    }
}

void isk_gc(VM* vm) {
    bool was_enabled = vm->gc_enabled;
    vm->gc_enabled = false;
    mark_roots(vm);
    trace_references(vm);
    sweep(vm);
    vm->next_gc = vm->bytes_allocated < (1u << 20) ? (1u << 20) : vm->bytes_allocated * 2;
    vm->gc_enabled = was_enabled;
}

void isk_free_objects(VM* vm) {
    Obj* object = vm->objects;
    while (object) {
        Obj* next = object->next;
        free_object(vm, object);
        object = next;
    }
    vm->objects = NULL;
    free(vm->gray);
    vm->gray = NULL;
    vm->gray_count = vm->gray_capacity = 0;
}

static Obj* allocate_object(VM* vm, size_t size, ObjType type) {
    Obj* obj = (Obj*)isk_realloc(vm, NULL, 0, size);
    obj->type = type;
    obj->marked = false;
    obj->next = vm->objects;
    vm->objects = obj;
    return obj;
}

/* ---------------- strings ---------------- */

static uint32_t hash_bytes(const char* chars, int length) {
    uint32_t hash = 2166136261u;
    for (int i = 0; i < length; i++) {
        hash ^= (uint8_t)chars[i];
        hash *= 16777619u;
    }
    return hash;
}

ObjString* isk_string_take(VM* vm, char* chars, int length) {
    ObjString* string = (ObjString*)allocate_object(vm, sizeof(ObjString), OBJ_STRING);
    string->length = length;
    string->chars = chars;
    string->hash = hash_bytes(chars, length);
    return string;
}

ObjString* isk_string_new(VM* vm, const char* chars, int length) {
    char* copy = (char*)isk_realloc(vm, NULL, 0, (size_t)length + 1);
    if (length) memcpy(copy, chars, (size_t)length);
    copy[length] = '\0';
    return isk_string_take(vm, copy, length);
}

ObjString* isk_string_format(VM* vm, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int len = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (len < 0) { va_end(args); return isk_string_new(vm, "", 0); }
    char* buffer = (char*)isk_realloc(vm, NULL, 0, (size_t)len + 1);
    vsnprintf(buffer, (size_t)len + 1, fmt, args);
    va_end(args);
    return isk_string_take(vm, buffer, len);
}

/* ---------------- list ---------------- */

ObjList* isk_list_new(VM* vm) {
    ObjList* list = (ObjList*)allocate_object(vm, sizeof(ObjList), OBJ_LIST);
    list->count = 0;
    list->capacity = 0;
    list->items = NULL;
    return list;
}

void isk_list_push(VM* vm, ObjList* list, Value value) {
    if (list->count >= list->capacity) {
        int old = list->capacity;
        list->capacity = old < 8 ? 8 : old * 2;
        list->items = (Value*)isk_realloc(vm, list->items,
            sizeof(Value) * old, sizeof(Value) * list->capacity);
    }
    list->items[list->count++] = value;
}

bool isk_list_get(ObjList* list, int64_t index, Value* out) {
    if (index < 0) index += list->count;
    if (index < 0 || index >= list->count) return false;
    *out = list->items[index];
    return true;
}

/* ---------------- map ---------------- */

#define MAP_TOMBSTONE (-1)

static bool value_is_hashable(Value v) {
    return v.type == VAL_NIL || v.type == VAL_BOOL || v.type == VAL_INT ||
           v.type == VAL_FLOAT || (v.type == VAL_OBJ && ISK_AS_OBJ(v)->type == OBJ_STRING);
}

static int map_find_slot(ObjMap* map, Value key, uint32_t hash, bool* found) {
    if (map->index_capacity == 0) { *found = false; return 0; }
    uint32_t mask = (uint32_t)map->index_capacity - 1;
    uint32_t slot = hash & mask;
    int first_tomb = -1;
    for (;;) {
        int entry = map->index[slot];
        if (entry == 0) {
            *found = false;
            return first_tomb >= 0 ? first_tomb : (int)slot;
        }
        if (entry == MAP_TOMBSTONE) {
            if (first_tomb < 0) first_tomb = (int)slot;
        } else {
            MapEntry* e = &map->entries[entry - 1];
            if (e->used && e->hash == hash && isk_values_equal(e->key, key)) {
                *found = true;
                return (int)slot;
            }
        }
        slot = (slot + 1) & mask;
    }
}

static void map_rebuild_index(VM* vm, ObjMap* map, int new_capacity) {
    int* index = (int*)isk_realloc(vm, NULL, 0, sizeof(int) * (size_t)new_capacity);
    memset(index, 0, sizeof(int) * (size_t)new_capacity);
    int old_index_size = map->index_capacity;
    isk_realloc(vm, map->index, sizeof(int) * (size_t)old_index_size, 0);
    map->index = index;
    map->index_capacity = new_capacity;
    map->index_used = 0;
    uint32_t mask = (uint32_t)new_capacity - 1;
    for (int i = 0; i < map->count; i++) {
        MapEntry* e = &map->entries[i];
        if (!e->used) continue;
        uint32_t slot = e->hash & mask;
        while (index[slot] != 0) slot = (slot + 1) & mask;
        index[slot] = i + 1;
        map->index_used++;
    }
}

ObjMap* isk_map_new(VM* vm) {
    ObjMap* map = (ObjMap*)allocate_object(vm, sizeof(ObjMap), OBJ_MAP);
    map->count = 0;
    map->capacity = 0;
    map->entries = NULL;
    map->index = NULL;
    map->index_capacity = 0;
    map->index_used = 0;
    return map;
}

bool isk_map_set(VM* vm, ObjMap* map, Value key, Value value) {
    if (!value_is_hashable(key)) return false;
    if (map->index_capacity == 0 ||
        (map->index_used + 1) * 10 >= map->index_capacity * 7) {
        int cap = map->index_capacity < 16 ? 16 : map->index_capacity * 2;
        map_rebuild_index(vm, map, cap);
    }
    uint32_t hash = isk_hash_value(key);
    bool found = false;
    int slot = map_find_slot(map, key, hash, &found);
    if (found) {
        int entry = map->index[slot];
        map->entries[entry - 1].value = value;
        return true;
    }
    if (map->count >= map->capacity) {
        int old = map->capacity;
        map->capacity = old < 8 ? 8 : old * 2;
        map->entries = (MapEntry*)isk_realloc(vm, map->entries,
            sizeof(MapEntry) * (size_t)old, sizeof(MapEntry) * (size_t)map->capacity);
        for (int i = old; i < map->capacity; i++) map->entries[i].used = false;
    }
    int entry_index = map->count;
    map->entries[entry_index].key = key;
    map->entries[entry_index].value = value;
    map->entries[entry_index].hash = hash;
    map->entries[entry_index].used = true;
    map->count++;
    if (map->index[slot] == 0) map->index_used++;
    map->index[slot] = entry_index + 1;
    return true;
}

bool isk_map_get(ObjMap* map, Value key, Value* out) {
    if (!value_is_hashable(key) || map->index_capacity == 0) return false;
    uint32_t hash = isk_hash_value(key);
    bool found = false;
    int slot = map_find_slot(map, key, hash, &found);
    if (!found) return false;
    *out = map->entries[map->index[slot] - 1].value;
    return true;
}

bool isk_map_delete(VM* vm, ObjMap* map, Value key) {
    (void)vm;
    if (!value_is_hashable(key) || map->index_capacity == 0) return false;
    uint32_t hash = isk_hash_value(key);
    bool found = false;
    int slot = map_find_slot(map, key, hash, &found);
    if (!found) return false;
    int entry = map->index[slot];
    map->entries[entry - 1].used = false;
    map->index[slot] = MAP_TOMBSTONE;
    map->count--;
    return true;
}

/* ---------------- range + iterator ---------------- */

ObjRange* isk_range_new(VM* vm, int64_t start, int64_t stop, int64_t step) {
    ObjRange* range = (ObjRange*)allocate_object(vm, sizeof(ObjRange), OBJ_RANGE);
    range->start = start;
    range->stop = stop;
    range->step = step;
    return range;
}

ObjIterator* isk_iterator_new(VM* vm, Value iterable) {
    if (!ISK_IS_OBJ(iterable)) return NULL;
    Obj* obj = ISK_AS_OBJ(iterable);
    if (obj->type == OBJ_ITERATOR) return (ObjIterator*)obj;
    ObjIterator* it = (ObjIterator*)allocate_object(vm, sizeof(ObjIterator), OBJ_ITERATOR);
    it->source = iterable;
    it->index = 0;
    it->current = 0;
    it->stop = 0;
    it->step = 1;
    switch (obj->type) {
        case OBJ_LIST: it->kind = ITER_LIST; break;
        case OBJ_STRING: it->kind = ITER_STRING; break;
        case OBJ_MAP: it->kind = ITER_MAP; break;
        case OBJ_RANGE: {
            ObjRange* r = (ObjRange*)obj;
            it->kind = ITER_RANGE;
            it->current = r->start;
            it->stop = r->stop;
            it->step = r->step;
            break;
        }
        default: return NULL;
    }
    return it;
}

bool isk_iterator_next(VM* vm, ObjIterator* it, Value* out) {
    switch (it->kind) {
        case ITER_LIST: {
            ObjList* list = ISK_AS_LIST(it->source);
            if (it->index >= list->count) return false;
            *out = list->items[it->index++];
            return true;
        }
        case ITER_STRING: {
            ObjString* s = ISK_AS_STRING(it->source);
            if (it->index >= s->length) return false;
            *out = ISK_OBJ(isk_string_new(vm, &s->chars[it->index], 1));
            it->index++;
            return true;
        }
        case ITER_MAP: {
            ObjMap* map = ISK_AS_MAP(it->source);
            while (it->index < map->count) {
                MapEntry* e = &map->entries[it->index++];
                if (e->used) { *out = e->key; return true; }
            }
            return false;
        }
        case ITER_RANGE: {
            if (it->step > 0 ? it->current >= it->stop : it->current <= it->stop) return false;
            *out = ISK_INT(it->current);
            it->current += it->step;
            return true;
        }
    }
    return false;
}

ObjNative* isk_native_new(VM* vm, const char* name, NativeFn fn, int arity) {
    ObjNative* native = (ObjNative*)allocate_object(vm, sizeof(ObjNative), OBJ_NATIVE);
    native->fn = fn;
    native->name = name;
    native->arity = arity;
    return native;
}

ObjFunction* isk_function_new(VM* vm, ObjString* name) {
    ObjFunction* function = (ObjFunction*)allocate_object(vm, sizeof(ObjFunction), OBJ_FUNCTION);
    function->arity = 0;
    function->upvalue_count = 0;
    function->chunk.code = NULL;
    function->chunk.count = 0;
    function->chunk.capacity = 0;
    function->chunk.constants = NULL;
    function->chunk.const_count = 0;
    function->chunk.const_capacity = 0;
    function->name = name;
    memset(function->upvalue_is_local, 0, sizeof(function->upvalue_is_local));
    memset(function->upvalue_index, 0, sizeof(function->upvalue_index));
    return function;
}

ObjClosure* isk_closure_new(VM* vm, ObjFunction* function) {
    ObjClosure* closure = (ObjClosure*)allocate_object(vm, sizeof(ObjClosure), OBJ_CLOSURE);
    closure->function = function;
    closure->upvalue_count = function->upvalue_count;
    if (closure->upvalue_count > 0) {
        closure->upvalues = (ObjUpvalue**)isk_realloc(vm, NULL, 0,
            sizeof(ObjUpvalue*) * (size_t)closure->upvalue_count);
        for (int i = 0; i < closure->upvalue_count; i++) closure->upvalues[i] = NULL;
    } else {
        closure->upvalues = NULL;
    }
    return closure;
}

/* ---------------- string builder ---------------- */

void isk_sb_init(StringBuilder* sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

static void sb_reserve(StringBuilder* sb, int extra) {
    if (sb->len + extra + 1 <= sb->cap) return;
    int cap = sb->cap < 32 ? 32 : sb->cap;
    while (cap < sb->len + extra + 1) cap *= 2;
    sb->data = (char*)realloc(sb->data, (size_t)cap);
    if (!sb->data) { fprintf(stderr, "iskra: out of memory\n"); exit(70); }
    sb->cap = cap;
}

void isk_sb_append(StringBuilder* sb, const char* text, int len) {
    if (len <= 0) return;
    sb_reserve(sb, len);
    memcpy(sb->data + sb->len, text, (size_t)len);
    sb->len += len;
    sb->data[sb->len] = '\0';
}

void isk_sb_append_cstr(StringBuilder* sb, const char* text) {
    isk_sb_append(sb, text, (int)strlen(text));
}

void isk_sb_append_char(StringBuilder* sb, char c) {
    sb_reserve(sb, 1);
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
}

char* isk_sb_take(StringBuilder* sb, int* out_len) {
    if (!sb->data) {
        sb->data = (char*)malloc(1);
        sb->data[0] = '\0';
        sb->cap = 1;
    }
    char* data = sb->data;
    if (out_len) *out_len = sb->len;
    sb->data = NULL;
    sb->len = sb->cap = 0;
    return data;
}

void isk_sb_free(StringBuilder* sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = sb->cap = 0;
}

/* ---------------- value helpers ---------------- */

const char* isk_type_name(Value value) {
    switch (value.type) {
        case VAL_NIL: return "nil";
        case VAL_BOOL: return "bool";
        case VAL_INT: return "int";
        case VAL_FLOAT: return "float";
        case VAL_OBJ: {
            switch (ISK_AS_OBJ(value)->type) {
                case OBJ_STRING: return "string";
                case OBJ_LIST: return "list";
                case OBJ_MAP: return "map";
                case OBJ_FUNCTION: return "function";
                case OBJ_CLOSURE: return "function";
                case OBJ_NATIVE: return "native";
                case OBJ_UPVALUE: return "upvalue";
                case OBJ_ITERATOR: return "iterator";
                case OBJ_RANGE: return "range";
            }
        }
    }
    return "value";
}

bool isk_is_truthy(Value value) {
    switch (value.type) {
        case VAL_NIL: return false;
        case VAL_BOOL: return ISK_AS_BOOL(value);
        case VAL_INT: return ISK_AS_INT(value) != 0;
        case VAL_FLOAT: return ISK_AS_FLOAT(value) != 0.0;
        case VAL_OBJ: {
            Obj* obj = ISK_AS_OBJ(value);
            switch (obj->type) {
                case OBJ_STRING: return ((ObjString*)obj)->length > 0;
                case OBJ_LIST: return ((ObjList*)obj)->count > 0;
                case OBJ_MAP: return ((ObjMap*)obj)->count > 0;
                default: return true;
            }
        }
    }
    return false;
}

static bool values_equal_depth(Value a, Value b, int depth) {
    if (a.type != b.type) {
        if (ISK_IS_NUM(a) && ISK_IS_NUM(b)) {
            double x = ISK_IS_INT(a) ? (double)ISK_AS_INT(a) : ISK_AS_FLOAT(a);
            double y = ISK_IS_INT(b) ? (double)ISK_AS_INT(b) : ISK_AS_FLOAT(b);
            return x == y;
        }
        return false;
    }
    switch (a.type) {
        case VAL_NIL: return true;
        case VAL_BOOL: return ISK_AS_BOOL(a) == ISK_AS_BOOL(b);
        case VAL_INT: return ISK_AS_INT(a) == ISK_AS_INT(b);
        case VAL_FLOAT: return ISK_AS_FLOAT(a) == ISK_AS_FLOAT(b);
        case VAL_OBJ: break;
    }
    if (ISK_AS_OBJ(a) == ISK_AS_OBJ(b)) return true;
    Obj* oa = ISK_AS_OBJ(a);
    Obj* ob = ISK_AS_OBJ(b);
    if (oa->type != ob->type || depth > 100) return false;
    switch (oa->type) {
        case OBJ_STRING: {
            ObjString* sa = (ObjString*)oa;
            ObjString* sb = (ObjString*)ob;
            return sa->length == sb->length && memcmp(sa->chars, sb->chars, (size_t)sa->length) == 0;
        }
        case OBJ_LIST: {
            ObjList* la = (ObjList*)oa;
            ObjList* lb = (ObjList*)ob;
            if (la->count != lb->count) return false;
            for (int i = 0; i < la->count; i++)
                if (!values_equal_depth(la->items[i], lb->items[i], depth + 1)) return false;
            return true;
        }
        case OBJ_MAP: {
            ObjMap* ma = (ObjMap*)oa;
            ObjMap* mb = (ObjMap*)ob;
            if (ma->count != mb->count) return false;
            for (int i = 0; i < ma->count; i++) {
                if (!ma->entries[i].used) continue;
                Value other;
                if (!isk_map_get(mb, ma->entries[i].key, &other)) return false;
                if (!values_equal_depth(ma->entries[i].value, other, depth + 1)) return false;
            }
            return true;
        }
        case OBJ_RANGE: {
            ObjRange* ra = (ObjRange*)oa;
            ObjRange* rb = (ObjRange*)ob;
            return ra->start == rb->start && ra->stop == rb->stop && ra->step == rb->step;
        }
        default: return false;
    }
}

bool isk_values_equal(Value a, Value b) {
    return values_equal_depth(a, b, 0);
}

static uint32_t hash_int(uint64_t x) {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return (uint32_t)x;
}

uint32_t isk_hash_value(Value value) {
    switch (value.type) {
        case VAL_NIL: return 0x9e3779b9u;
        case VAL_BOOL: return ISK_AS_BOOL(value) ? 0x1234567u : 0x89abcdefu;
        case VAL_INT: return hash_int((uint64_t)ISK_AS_INT(value));
        case VAL_FLOAT: {
            double d = ISK_AS_FLOAT(value);
            if (d == (double)(int64_t)d && fabs(d) < 9.2e18)
                return hash_int((uint64_t)(int64_t)d);
            uint64_t bits;
            memcpy(&bits, &d, sizeof(bits));
            return hash_int(bits);
        }
        case VAL_OBJ: {
            Obj* obj = ISK_AS_OBJ(value);
            if (obj->type == OBJ_STRING) return ((ObjString*)obj)->hash;
            return hash_int((uint64_t)(uintptr_t)obj);
        }
    }
    return 0;
}

static void append_float(StringBuilder* sb, double d) {
    if (isnan(d)) { isk_sb_append_cstr(sb, "nan"); return; }
    if (isinf(d)) { isk_sb_append_cstr(sb, d < 0 ? "-inf" : "inf"); return; }
    char buffer[64];
    int len = snprintf(buffer, sizeof(buffer), "%.15g", d);
    bool has_dot = false;
    for (int i = 0; i < len; i++) {
        if (buffer[i] == '.' || buffer[i] == 'e' || buffer[i] == 'E') { has_dot = true; break; }
    }
    isk_sb_append(sb, buffer, len);
    if (!has_dot) isk_sb_append_cstr(sb, ".0");
}

static void print_string_quoted(StringBuilder* sb, ObjString* s) {
    isk_sb_append_char(sb, '"');
    for (int i = 0; i < s->length; i++) {
        char c = s->chars[i];
        switch (c) {
            case '"': isk_sb_append_cstr(sb, "\\\""); break;
            case '\\': isk_sb_append_cstr(sb, "\\\\"); break;
            case '\n': isk_sb_append_cstr(sb, "\\n"); break;
            case '\r': isk_sb_append_cstr(sb, "\\r"); break;
            case '\t': isk_sb_append_cstr(sb, "\\t"); break;
            default: isk_sb_append_char(sb, c); break;
        }
    }
    isk_sb_append_char(sb, '"');
}

static void print_value_inner(VM* vm, Value value, StringBuilder* sb, int depth, bool quote_strings) {
    (void)vm;
    if (depth > 20) { isk_sb_append_cstr(sb, "..."); return; }
    switch (value.type) {
        case VAL_NIL: isk_sb_append_cstr(sb, "nil"); break;
        case VAL_BOOL: isk_sb_append_cstr(sb, ISK_AS_BOOL(value) ? "true" : "false"); break;
        case VAL_INT: {
            char buffer[32];
            int len = snprintf(buffer, sizeof(buffer), "%" PRId64, ISK_AS_INT(value));
            isk_sb_append(sb, buffer, len);
            break;
        }
        case VAL_FLOAT: append_float(sb, ISK_AS_FLOAT(value)); break;
        case VAL_OBJ: {
            Obj* obj = ISK_AS_OBJ(value);
            switch (obj->type) {
                case OBJ_STRING: {
                    ObjString* s = (ObjString*)obj;
                    if (quote_strings) print_string_quoted(sb, s);
                    else isk_sb_append(sb, s->chars, s->length);
                    break;
                }
                case OBJ_LIST: {
                    ObjList* list = (ObjList*)obj;
                    isk_sb_append_char(sb, '[');
                    for (int i = 0; i < list->count; i++) {
                        if (i) isk_sb_append_cstr(sb, ", ");
                        print_value_inner(vm, list->items[i], sb, depth + 1, true);
                    }
                    isk_sb_append_char(sb, ']');
                    break;
                }
                case OBJ_MAP: {
                    ObjMap* map = (ObjMap*)obj;
                    isk_sb_append_char(sb, '{');
                    bool first = true;
                    for (int i = 0; i < map->count; i++) {
                        if (!map->entries[i].used) continue;
                        if (!first) isk_sb_append_cstr(sb, ", ");
                        first = false;
                        print_value_inner(vm, map->entries[i].key, sb, depth + 1, true);
                        isk_sb_append_cstr(sb, ": ");
                        print_value_inner(vm, map->entries[i].value, sb, depth + 1, true);
                    }
                    isk_sb_append_char(sb, '}');
                    break;
                }
                case OBJ_FUNCTION: {
                    ObjFunction* fn = (ObjFunction*)obj;
                    isk_sb_append_cstr(sb, "<fn ");
                    if (fn->name) isk_sb_append(sb, fn->name->chars, fn->name->length);
                    else isk_sb_append_cstr(sb, "anonymous");
                    isk_sb_append_char(sb, '>');
                    break;
                }
                case OBJ_CLOSURE: {
                    ObjFunction* fn = ((ObjClosure*)obj)->function;
                    isk_sb_append_cstr(sb, "<fn ");
                    if (fn->name) isk_sb_append(sb, fn->name->chars, fn->name->length);
                    else isk_sb_append_cstr(sb, "anonymous");
                    isk_sb_append_char(sb, '>');
                    break;
                }
                case OBJ_NATIVE:
                    isk_sb_append_cstr(sb, "<native ");
                    isk_sb_append_cstr(sb, ((ObjNative*)obj)->name);
                    isk_sb_append_char(sb, '>');
                    break;
                case OBJ_RANGE: {
                    ObjRange* r = (ObjRange*)obj;
                    char buffer[96];
                    int len = snprintf(buffer, sizeof(buffer), "<range %" PRId64 "..%" PRId64 ":%" PRId64 ">",
                                       r->start, r->stop, r->step);
                    isk_sb_append(sb, buffer, len);
                    break;
                }
                case OBJ_ITERATOR: isk_sb_append_cstr(sb, "<iterator>"); break;
                case OBJ_UPVALUE: isk_sb_append_cstr(sb, "<upvalue>"); break;
            }
            break;
        }
    }
}

void isk_print_value(VM* vm, Value value, StringBuilder* sb, int depth) {
    print_value_inner(vm, value, sb, depth, false);
}

ObjString* isk_value_to_string(VM* vm, Value value) {
    StringBuilder sb;
    isk_sb_init(&sb);
    print_value_inner(vm, value, &sb, 0, false);
    int len;
    char* data = isk_sb_take(&sb, &len);
    ObjString* result = isk_string_take(vm, data, len);
    return result;
}
