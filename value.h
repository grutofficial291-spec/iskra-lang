#ifndef ISKRA_VALUE_H
#define ISKRA_VALUE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define ISKRA_VERSION "0.1.0"
#define ISK_MAX_LOCALS 256
#define ISK_MAX_UPVALUES 256
#define ISK_MAX_FRAMES 256
#define ISK_STACK_MAX (ISK_MAX_FRAMES * ISK_MAX_LOCALS)
#define ISK_MAX_CONSTANTS 65536

typedef struct VM VM;
typedef struct Obj Obj;
typedef struct ObjString ObjString;
typedef struct ObjList ObjList;
typedef struct ObjMap ObjMap;
typedef struct ObjFunction ObjFunction;
typedef struct ObjClosure ObjClosure;
typedef struct ObjNative ObjNative;
typedef struct ObjUpvalue ObjUpvalue;
typedef struct ObjIterator ObjIterator;
typedef struct ObjRange ObjRange;

typedef enum { VAL_NIL, VAL_BOOL, VAL_INT, VAL_FLOAT, VAL_OBJ } ValueType;

typedef struct Value {
    ValueType type;
    union {
        bool boolean;
        int64_t integer;
        double floating;
        Obj* obj;
    } as;
} Value;

#define ISK_NIL      ((Value){ VAL_NIL,  { .integer = 0 } })
#define ISK_BOOL(v)  ((Value){ VAL_BOOL, { .boolean = (v) } })
#define ISK_INT(v)   ((Value){ VAL_INT,  { .integer = (v) } })
#define ISK_FLOAT(v) ((Value){ VAL_FLOAT,{ .floating = (v) } })
#define ISK_OBJ(v)   ((Value){ VAL_OBJ,  { .obj = (Obj*)(v) } })

#define ISK_IS_NIL(v)   ((v).type == VAL_NIL)
#define ISK_IS_BOOL(v)  ((v).type == VAL_BOOL)
#define ISK_IS_INT(v)   ((v).type == VAL_INT)
#define ISK_IS_FLOAT(v) ((v).type == VAL_FLOAT)
#define ISK_IS_NUM(v)   ((v).type == VAL_INT || (v).type == VAL_FLOAT)
#define ISK_IS_OBJ(v)   ((v).type == VAL_OBJ)
#define ISK_AS_BOOL(v)  ((v).as.boolean)
#define ISK_AS_INT(v)   ((v).as.integer)
#define ISK_AS_FLOAT(v) ((v).as.floating)
#define ISK_AS_OBJ(v)   ((v).as.obj)
#define ISK_AS_STRING(v) ((ObjString*)(v).as.obj)
#define ISK_AS_LIST(v)   ((ObjList*)(v).as.obj)
#define ISK_AS_MAP(v)    ((ObjMap*)(v).as.obj)
#define ISK_AS_CLOSURE(v)((ObjClosure*)(v).as.obj)
#define ISK_AS_NATIVE(v) ((ObjNative*)(v).as.obj)

typedef struct Instruction {
    uint8_t op;
    int a;
    int b;
    int line;
} Instruction;

typedef struct Chunk {
    Instruction* code;
    int count;
    int capacity;
    Value* constants;
    int const_count;
    int const_capacity;
} Chunk;

typedef enum {
    OBJ_STRING, OBJ_LIST, OBJ_MAP, OBJ_FUNCTION, OBJ_CLOSURE,
    OBJ_NATIVE, OBJ_UPVALUE, OBJ_ITERATOR, OBJ_RANGE
} ObjType;

struct Obj {
    ObjType type;
    bool marked;
    Obj* next;
};

struct ObjString {
    Obj obj;
    int length;
    uint32_t hash;
    char* chars;
};

struct ObjList {
    Obj obj;
    int count;
    int capacity;
    Value* items;
};

typedef struct MapEntry {
    Value key;
    Value value;
    uint32_t hash;
    bool used;
} MapEntry;

struct ObjMap {
    Obj obj;
    int count;
    int capacity;
    MapEntry* entries;
    int* index;
    int index_capacity;
    int index_used;
};

struct ObjFunction {
    Obj obj;
    int arity;
    int upvalue_count;
    Chunk chunk;
    ObjString* name;
    uint8_t upvalue_is_local[ISK_MAX_UPVALUES];
    uint8_t upvalue_index[ISK_MAX_UPVALUES];
};

struct ObjUpvalue {
    Obj obj;
    Value* location;
    Value closed;
    struct ObjUpvalue* next;
};

struct ObjClosure {
    Obj obj;
    ObjFunction* function;
    ObjUpvalue** upvalues;
    int upvalue_count;
};

typedef bool (*NativeFn)(VM* vm, int argc, Value* args, Value* out);

struct ObjNative {
    Obj obj;
    NativeFn fn;
    const char* name;
    int arity;
};

typedef enum { ITER_LIST, ITER_STRING, ITER_MAP, ITER_RANGE } IterKind;

struct ObjIterator {
    Obj obj;
    IterKind kind;
    Value source;
    int64_t index;
    int64_t current;
    int64_t stop;
    int64_t step;
};

struct ObjRange {
    Obj obj;
    int64_t start;
    int64_t stop;
    int64_t step;
};

typedef struct CallFrame {
    ObjClosure* closure;
    int ip;
    Value* slots;
} CallFrame;

struct VM {
    Value stack[ISK_STACK_MAX];
    Value* stack_top;
    CallFrame frames[ISK_MAX_FRAMES];
    int frame_count;
    ObjMap* globals;
    ObjUpvalue* open_upvalues;
    size_t bytes_allocated;
    size_t next_gc;
    bool gc_enabled;
    Obj* objects;
    Obj** gray;
    int gray_count;
    int gray_capacity;
    bool has_error;
    char error[1024];
    bool gfx_active;
};

typedef struct StringBuilder {
    char* data;
    int len;
    int cap;
} StringBuilder;

/* memory + gc */
void* isk_realloc(VM* vm, void* ptr, size_t old_size, size_t new_size);
void isk_gc(VM* vm);
void isk_free_objects(VM* vm);
void isk_mark_value(VM* vm, Value value);
void isk_mark_object(VM* vm, Obj* obj);

/* objects */
ObjString* isk_string_new(VM* vm, const char* chars, int length);
ObjString* isk_string_take(VM* vm, char* chars, int length);
ObjString* isk_string_format(VM* vm, const char* fmt, ...);
ObjList* isk_list_new(VM* vm);
void isk_list_push(VM* vm, ObjList* list, Value value);
bool isk_list_get(ObjList* list, int64_t index, Value* out);
ObjMap* isk_map_new(VM* vm);
bool isk_map_set(VM* vm, ObjMap* map, Value key, Value value);
bool isk_map_get(ObjMap* map, Value key, Value* out);
bool isk_map_delete(VM* vm, ObjMap* map, Value key);
ObjRange* isk_range_new(VM* vm, int64_t start, int64_t stop, int64_t step);
ObjIterator* isk_iterator_new(VM* vm, Value iterable);
bool isk_iterator_next(VM* vm, ObjIterator* it, Value* out);
ObjNative* isk_native_new(VM* vm, const char* name, NativeFn fn, int arity);
ObjFunction* isk_function_new(VM* vm, ObjString* name);
ObjClosure* isk_closure_new(VM* vm, ObjFunction* function);

/* value helpers */
bool isk_is_truthy(Value value);
bool isk_values_equal(Value a, Value b);
uint32_t isk_hash_value(Value value);
const char* isk_type_name(Value value);
ObjString* isk_value_to_string(VM* vm, Value value);
void isk_print_value(VM* vm, Value value, StringBuilder* sb, int depth);
void isk_sb_init(StringBuilder* sb);
void isk_sb_append(StringBuilder* sb, const char* text, int len);
void isk_sb_append_cstr(StringBuilder* sb, const char* text);
void isk_sb_append_char(StringBuilder* sb, char c);
char* isk_sb_take(StringBuilder* sb, int* out_len);
void isk_sb_free(StringBuilder* sb);

/* vm */
void isk_vm_init(VM* vm);
void isk_vm_free(VM* vm);
bool isk_vm_run(VM* vm, ObjFunction* script);
void isk_vm_push(VM* vm, Value value);
Value isk_vm_pop(VM* vm);
Value isk_vm_peek(VM* vm, int distance);
bool isk_vm_runtime_error(VM* vm, const char* fmt, ...);
void isk_define_native(VM* vm, const char* name, NativeFn fn, int arity);
void isk_define_global(VM* vm, const char* name, Value value);
bool isk_vm_get_global(VM* vm, const char* name, Value* out);
void isk_install_builtins(VM* vm);
void isk_install_gfx(VM* vm);

#endif
