#include "value.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <limits.h>
#include <float.h>

static bool want(VM* vm, int argc, int min, int max, const char* name) {
    if (argc < min || (max >= 0 && argc > max)) {
        if (min == max) return isk_vm_runtime_error(vm, "%s() expects %d arguments, got %d", name, min, argc);
        return isk_vm_runtime_error(vm, "%s() expects %d..%d arguments, got %d", name, min, max, argc);
    }
    return true;
}

static bool want_string(VM* vm, Value value, const char* name) {
    if (value.type != VAL_OBJ || ISK_AS_OBJ(value)->type != OBJ_STRING)
        return isk_vm_runtime_error(vm, "%s() expects a string", name);
    return true;
}

static bool want_list(VM* vm, Value value, const char* name) {
    if (value.type != VAL_OBJ || ISK_AS_OBJ(value)->type != OBJ_LIST)
        return isk_vm_runtime_error(vm, "%s() expects a list", name);
    return true;
}

static bool want_map(VM* vm, Value value, const char* name) {
    if (value.type != VAL_OBJ || ISK_AS_OBJ(value)->type != OBJ_MAP)
        return isk_vm_runtime_error(vm, "%s() expects a map", name);
    return true;
}

static bool to_int(VM* vm, Value value, int64_t* out) {
    if (value.type == VAL_INT) { *out = ISK_AS_INT(value); return true; }
    if (value.type == VAL_FLOAT) {
        double d = ISK_AS_FLOAT(value);
        if (d != d || d > 9.2e18 || d < -9.2e18) {
            isk_vm_runtime_error(vm, "number is out of integer range");
            return false;
        }
        *out = (int64_t)d;
        return true;
    }
    if (value.type == VAL_BOOL) { *out = ISK_AS_BOOL(value) ? 1 : 0; return true; }
    if (value.type == VAL_OBJ && ISK_AS_OBJ(value)->type == OBJ_STRING) {
        const char* s = ISK_AS_STRING(value)->chars;
        char* end = NULL;
        errno = 0;
        long long v = strtoll(s, &end, 0);
        if (end == s || errno == ERANGE) {
            isk_vm_runtime_error(vm, "cannot convert '%s' to int", s);
            return false;
        }
        *out = (int64_t)v;
        return true;
    }
    isk_vm_runtime_error(vm, "cannot convert %s to int", isk_type_name(value));
    return false;
}

static bool to_float(VM* vm, Value value, double* out) {
    if (value.type == VAL_FLOAT) { *out = ISK_AS_FLOAT(value); return true; }
    if (value.type == VAL_INT) { *out = (double)ISK_AS_INT(value); return true; }
    if (value.type == VAL_BOOL) { *out = ISK_AS_BOOL(value) ? 1.0 : 0.0; return true; }
    if (value.type == VAL_OBJ && ISK_AS_OBJ(value)->type == OBJ_STRING) {
        const char* s = ISK_AS_STRING(value)->chars;
        char* end = NULL;
        errno = 0;
        double v = strtod(s, &end);
        if (end == s || errno == ERANGE) {
            isk_vm_runtime_error(vm, "cannot convert '%s' to float", s);
            return false;
        }
        *out = v;
        return true;
    }
    isk_vm_runtime_error(vm, "cannot convert %s to float", isk_type_name(value));
    return false;
}

static Value take_builder(VM* vm, StringBuilder* sb) {
    int len;
    char* chars = isk_sb_take(sb, &len);
    return ISK_OBJ(isk_string_take(vm, chars, len));
}

static bool find_substring(const char* hay, int hay_len, const char* needle, int needle_len, int start) {
    if (needle_len == 0) return start <= hay_len;
    for (int i = start; i + needle_len <= hay_len; i++) {
        if (memcmp(hay + i, needle, (size_t)needle_len) == 0) return true;
    }
    return false;
}

static int index_substring(const char* hay, int hay_len, const char* needle, int needle_len, int start) {
    if (needle_len == 0) return start <= hay_len ? start : -1;
    for (int i = start; i + needle_len <= hay_len; i++) {
        if (memcmp(hay + i, needle, (size_t)needle_len) == 0) return i;
    }
    return -1;
}

/* ---------------- core ---------------- */

static bool bi_print(VM* vm, int argc, Value* args, Value* out) {
    StringBuilder sb;
    isk_sb_init(&sb);
    for (int i = 0; i < argc; i++) {
        if (i) isk_sb_append_char(&sb, ' ');
        isk_print_value(vm, args[i], &sb, 0);
    }
    isk_sb_append_char(&sb, '\n');
    fwrite(sb.data, 1, (size_t)sb.len, stdout);
    fflush(stdout);
    isk_sb_free(&sb);
    *out = ISK_NIL;
    return true;
}

static bool bi_write(VM* vm, int argc, Value* args, Value* out) {
    StringBuilder sb;
    isk_sb_init(&sb);
    for (int i = 0; i < argc; i++) {
        if (i) isk_sb_append_char(&sb, ' ');
        isk_print_value(vm, args[i], &sb, 0);
    }
    fwrite(sb.data, 1, (size_t)sb.len, stdout);
    fflush(stdout);
    isk_sb_free(&sb);
    *out = ISK_NIL;
    return true;
}

static bool bi_str(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "str")) return false;
    *out = ISK_OBJ(isk_value_to_string(vm, args[0]));
    return true;
}

static bool bi_int(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "int")) return false;
    int64_t v;
    if (!to_int(vm, args[0], &v)) return false;
    *out = ISK_INT(v);
    return true;
}

static bool bi_float(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "float")) return false;
    double v;
    if (!to_float(vm, args[0], &v)) return false;
    *out = ISK_FLOAT(v);
    return true;
}

static bool bi_bool(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (!want(vm, argc, 1, 1, "bool")) return false;
    *out = ISK_BOOL(isk_is_truthy(args[0]));
    return true;
}

static bool bi_type(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (!want(vm, argc, 1, 1, "type")) return false;
    const char* name = isk_type_name(args[0]);
    *out = ISK_OBJ(isk_string_new(vm, name, (int)strlen(name)));
    return true;
}

static int64_t range_count(ObjRange* r) {
    if (r->step > 0) {
        if (r->start >= r->stop) return 0;
        return (r->stop - r->start + r->step - 1) / r->step;
    }
    if (r->start <= r->stop) return 0;
    return (r->start - r->stop - r->step - 1) / (-r->step);
}

static bool bi_len(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "len")) return false;
    Value v = args[0];
    if (v.type == VAL_OBJ) {
        Obj* obj = ISK_AS_OBJ(v);
        if (obj->type == OBJ_STRING) { *out = ISK_INT(((ObjString*)obj)->length); return true; }
        if (obj->type == OBJ_LIST) { *out = ISK_INT(((ObjList*)obj)->count); return true; }
        if (obj->type == OBJ_MAP) { *out = ISK_INT(((ObjMap*)obj)->count); return true; }
        if (obj->type == OBJ_RANGE) { *out = ISK_INT(range_count((ObjRange*)obj)); return true; }
    }
    return isk_vm_runtime_error(vm, "len() does not work on %s", isk_type_name(v));
}

/* ---------------- lists ---------------- */

static bool bi_push(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "push")) return false;
    if (!want_list(vm, args[0], "push")) return false;
    isk_list_push(vm, ISK_AS_LIST(args[0]), args[1]);
    *out = ISK_NIL;
    return true;
}

static bool bi_pop(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 2, "pop")) return false;
    if (!want_list(vm, args[0], "pop")) return false;
    ObjList* list = ISK_AS_LIST(args[0]);
    if (list->count == 0) { *out = ISK_NIL; return true; }
    int64_t index = list->count - 1;
    if (argc == 2 && !to_int(vm, args[1], &index)) return false;
    if (index < 0) index += list->count;
    if (index < 0 || index >= list->count) return isk_vm_runtime_error(vm, "pop() index out of range");
    Value result = list->items[index];
    for (int i = (int)index; i < list->count - 1; i++) list->items[i] = list->items[i + 1];
    list->count--;
    *out = result;
    return true;
}

static bool bi_insert(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 3, 3, "insert")) return false;
    if (!want_list(vm, args[0], "insert")) return false;
    int64_t index;
    if (!to_int(vm, args[1], &index)) return false;
    ObjList* list = ISK_AS_LIST(args[0]);
    if (index < 0) index += list->count;
    if (index < 0) index = 0;
    if (index > list->count) index = list->count;
    isk_list_push(vm, list, ISK_NIL);
    for (int i = list->count - 1; i > (int)index; i--) list->items[i] = list->items[i - 1];
    list->items[index] = args[2];
    *out = ISK_NIL;
    return true;
}

static bool bi_remove(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "remove")) return false;
    if (!want_list(vm, args[0], "remove")) return false;
    int64_t index;
    if (!to_int(vm, args[1], &index)) return false;
    ObjList* list = ISK_AS_LIST(args[0]);
    if (index < 0) index += list->count;
    if (index < 0 || index >= list->count) return isk_vm_runtime_error(vm, "remove() index out of range");
    Value result = list->items[index];
    for (int i = (int)index; i < list->count - 1; i++) list->items[i] = list->items[i + 1];
    list->count--;
    *out = result;
    return true;
}

static bool sort_value(VM* vm, Value a, Value b, int* out) {
    if (ISK_IS_NUM(a) && ISK_IS_NUM(b)) {
        double x = ISK_IS_INT(a) ? (double)ISK_AS_INT(a) : ISK_AS_FLOAT(a);
        double y = ISK_IS_INT(b) ? (double)ISK_AS_INT(b) : ISK_AS_FLOAT(b);
        *out = x < y ? -1 : (x > y ? 1 : 0);
        return true;
    }
    if (a.type == VAL_OBJ && b.type == VAL_OBJ &&
        ISK_AS_OBJ(a)->type == OBJ_STRING && ISK_AS_OBJ(b)->type == OBJ_STRING) {
        ObjString* sa = ISK_AS_STRING(a);
        ObjString* sb = ISK_AS_STRING(b);
        int n = sa->length < sb->length ? sa->length : sb->length;
        int cmp = memcmp(sa->chars, sb->chars, (size_t)n);
        if (cmp == 0) cmp = sa->length < sb->length ? -1 : (sa->length > sb->length ? 1 : 0);
        *out = cmp < 0 ? -1 : (cmp > 0 ? 1 : 0);
        return true;
    }
    return isk_vm_runtime_error(vm, "sort() needs all numbers or all strings");
}

static bool bi_sort(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "sort")) return false;
    if (!want_list(vm, args[0], "sort")) return false;
    ObjList* list = ISK_AS_LIST(args[0]);
    for (int i = 1; i < list->count; i++) {
        Value key = list->items[i];
        int j = i - 1;
        while (j >= 0) {
            int cmp;
            if (!sort_value(vm, list->items[j], key, &cmp)) return false;
            if (cmp <= 0) break;
            list->items[j + 1] = list->items[j];
            j--;
        }
        list->items[j + 1] = key;
    }
    *out = ISK_NIL;
    return true;
}

static bool bi_reverse(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "reverse")) return false;
    if (args[0].type == VAL_OBJ && ISK_AS_OBJ(args[0])->type == OBJ_LIST) {
        ObjList* list = ISK_AS_LIST(args[0]);
        for (int i = 0; i < list->count / 2; i++) {
            Value tmp = list->items[i];
            list->items[i] = list->items[list->count - 1 - i];
            list->items[list->count - 1 - i] = tmp;
        }
        *out = ISK_NIL;
        return true;
    }
    if (args[0].type == VAL_OBJ && ISK_AS_OBJ(args[0])->type == OBJ_STRING) {
        ObjString* s = ISK_AS_STRING(args[0]);
        StringBuilder sb;
        isk_sb_init(&sb);
        for (int i = s->length - 1; i >= 0; i--) isk_sb_append_char(&sb, s->chars[i]);
        *out = take_builder(vm, &sb);
        return true;
    }
    return isk_vm_runtime_error(vm, "reverse() expects a list or string");
}

static bool bi_slice(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 3, "slice")) return false;
    Value v = args[0];
    int64_t length = 0;
    bool is_string = false;
    if (v.type == VAL_OBJ && ISK_AS_OBJ(v)->type == OBJ_STRING) {
        length = ISK_AS_STRING(v)->length;
        is_string = true;
    } else if (v.type == VAL_OBJ && ISK_AS_OBJ(v)->type == OBJ_LIST) {
        length = ISK_AS_LIST(v)->count;
    } else {
        return isk_vm_runtime_error(vm, "slice() expects a list or string");
    }
    int64_t start = 0, end = length;
    if (argc >= 2 && !ISK_IS_NIL(args[1])) { if (!to_int(vm, args[1], &start)) return false; }
    if (argc >= 3 && !ISK_IS_NIL(args[2])) { if (!to_int(vm, args[2], &end)) return false; }
    if (start < 0) start += length;
    if (end < 0) end += length;
    if (start < 0) start = 0;
    if (end < 0) end = 0;
    if (start > length) start = length;
    if (end > length) end = length;
    if (end < start) end = start;
    if (is_string) {
        ObjString* s = ISK_AS_STRING(v);
        *out = ISK_OBJ(isk_string_new(vm, s->chars + start, (int)(end - start)));
        return true;
    }
    ObjList* src = ISK_AS_LIST(v);
    ObjList* list = isk_list_new(vm);
    isk_vm_push(vm, ISK_OBJ(list));
    for (int64_t i = start; i < end; i++) isk_list_push(vm, list, src->items[i]);
    *out = isk_vm_peek(vm, 0);
    isk_vm_pop(vm);
    return true;
}

static bool bi_list(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "list")) return false;
    ObjList* list = isk_list_new(vm);
    isk_vm_push(vm, ISK_OBJ(list));
    if (args[0].type == VAL_OBJ && ISK_AS_OBJ(args[0])->type == OBJ_LIST) {
        ObjList* src = ISK_AS_LIST(args[0]);
        for (int i = 0; i < src->count; i++) isk_list_push(vm, list, src->items[i]);
    } else {
        ObjIterator* it = isk_iterator_new(vm, args[0]);
        if (!it) {
            isk_vm_pop(vm);
            return isk_vm_runtime_error(vm, "%s is not iterable", isk_type_name(args[0]));
        }
        Value value;
        while (isk_iterator_next(vm, it, &value)) isk_list_push(vm, list, value);
    }
    *out = isk_vm_peek(vm, 0);
    isk_vm_pop(vm);
    return true;
}

static bool bi_sum(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "sum")) return false;
    ObjIterator* it = isk_iterator_new(vm, args[0]);
    if (!it) return isk_vm_runtime_error(vm, "sum() expects an iterable");
    Value value;
    bool has_int = true;
    int64_t int_sum = 0;
    double float_sum = 0.0;
    while (isk_iterator_next(vm, it, &value)) {
        if (ISK_IS_INT(value)) {
            int_sum = (int64_t)((uint64_t)int_sum + (uint64_t)ISK_AS_INT(value));
            if (has_int) float_sum = (double)int_sum;
        } else if (ISK_IS_FLOAT(value)) {
            if (has_int) { float_sum = (double)int_sum; has_int = false; }
            float_sum += ISK_AS_FLOAT(value);
        } else {
            return isk_vm_runtime_error(vm, "sum() needs numbers");
        }
    }
    *out = has_int ? ISK_INT(int_sum) : ISK_FLOAT(float_sum);
    return true;
}

/* ---------------- maps ---------------- */

static bool bi_keys(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "keys")) return false;
    if (!want_map(vm, args[0], "keys")) return false;
    ObjMap* map = ISK_AS_MAP(args[0]);
    ObjList* list = isk_list_new(vm);
    isk_vm_push(vm, ISK_OBJ(list));
    for (int i = 0; i < map->count; i++)
        if (map->entries[i].used) isk_list_push(vm, list, map->entries[i].key);
    *out = isk_vm_peek(vm, 0);
    isk_vm_pop(vm);
    return true;
}

static bool bi_values(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "values")) return false;
    if (!want_map(vm, args[0], "values")) return false;
    ObjMap* map = ISK_AS_MAP(args[0]);
    ObjList* list = isk_list_new(vm);
    isk_vm_push(vm, ISK_OBJ(list));
    for (int i = 0; i < map->count; i++)
        if (map->entries[i].used) isk_list_push(vm, list, map->entries[i].value);
    *out = isk_vm_peek(vm, 0);
    isk_vm_pop(vm);
    return true;
}

static bool bi_has(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "has")) return false;
    if (args[0].type == VAL_OBJ && ISK_AS_OBJ(args[0])->type == OBJ_MAP) {
        Value value;
        *out = ISK_BOOL(isk_map_get(ISK_AS_MAP(args[0]), args[1], &value));
        return true;
    }
    if (args[0].type == VAL_OBJ && ISK_AS_OBJ(args[0])->type == OBJ_LIST) {
        ObjList* list = ISK_AS_LIST(args[0]);
        for (int i = 0; i < list->count; i++)
            if (isk_values_equal(list->items[i], args[1])) { *out = ISK_BOOL(true); return true; }
        *out = ISK_BOOL(false);
        return true;
    }
    if (args[0].type == VAL_OBJ && ISK_AS_OBJ(args[0])->type == OBJ_STRING &&
        args[1].type == VAL_OBJ && ISK_AS_OBJ(args[1])->type == OBJ_STRING) {
        ObjString* s = ISK_AS_STRING(args[0]);
        ObjString* sub = ISK_AS_STRING(args[1]);
        *out = ISK_BOOL(find_substring(s->chars, s->length, sub->chars, sub->length, 0));
        return true;
    }
    return isk_vm_runtime_error(vm, "has() expects a map, list or string");
}

static bool bi_map_delete(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "map_delete")) return false;
    if (!want_map(vm, args[0], "map_delete")) return false;
    *out = ISK_BOOL(isk_map_delete(vm, ISK_AS_MAP(args[0]), args[1]));
    return true;
}

/* ---------------- strings ---------------- */

static bool bi_split(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 2, "split")) return false;
    if (!want_string(vm, args[0], "split")) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    ObjString* sep = NULL;
    if (argc == 2) {
        if (!want_string(vm, args[1], "split")) return false;
        sep = ISK_AS_STRING(args[1]);
    }
    ObjList* list = isk_list_new(vm);
    isk_vm_push(vm, ISK_OBJ(list));
    if (!sep || sep->length == 0) {
        for (int i = 0; i < s->length; i++) {
            Value piece = ISK_OBJ(isk_string_new(vm, s->chars + i, 1));
            isk_list_push(vm, list, piece);
        }
    } else {
        int start = 0;
        while (start <= s->length) {
            int at = index_substring(s->chars, s->length, sep->chars, sep->length, start);
            if (at < 0) {
                Value piece = ISK_OBJ(isk_string_new(vm, s->chars + start, s->length - start));
                isk_list_push(vm, list, piece);
                break;
            }
            Value piece = ISK_OBJ(isk_string_new(vm, s->chars + start, at - start));
            isk_list_push(vm, list, piece);
            start = at + sep->length;
        }
    }
    *out = isk_vm_peek(vm, 0);
    isk_vm_pop(vm);
    return true;
}

static bool bi_join(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 2, "join")) return false;
    if (!want_list(vm, args[0], "join")) return false;
    ObjList* list = ISK_AS_LIST(args[0]);
    const char* sep = "";
    int sep_len = 0;
    if (argc == 2) {
        if (!want_string(vm, args[1], "join")) return false;
        sep = ISK_AS_STRING(args[1])->chars;
        sep_len = ISK_AS_STRING(args[1])->length;
    }
    StringBuilder sb;
    isk_sb_init(&sb);
    for (int i = 0; i < list->count; i++) {
        if (i) isk_sb_append(&sb, sep, sep_len);
        Value text = list->items[i];
        if (text.type == VAL_OBJ && ISK_AS_OBJ(text)->type == OBJ_STRING) {
            ObjString* s = ISK_AS_STRING(text);
            isk_sb_append(&sb, s->chars, s->length);
        } else {
            ObjString* s = isk_value_to_string(vm, text);
            isk_sb_append(&sb, s->chars, s->length);
        }
    }
    *out = take_builder(vm, &sb);
    return true;
}

static bool bi_replace(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 3, 3, "replace")) return false;
    if (!want_string(vm, args[0], "replace") || !want_string(vm, args[1], "replace") ||
        !want_string(vm, args[2], "replace")) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    ObjString* from = ISK_AS_STRING(args[1]);
    ObjString* to = ISK_AS_STRING(args[2]);
    if (from->length == 0) { *out = args[0]; return true; }
    StringBuilder sb;
    isk_sb_init(&sb);
    int start = 0;
    while (start < s->length) {
        int at = index_substring(s->chars, s->length, from->chars, from->length, start);
        if (at < 0) {
            isk_sb_append(&sb, s->chars + start, s->length - start);
            break;
        }
        isk_sb_append(&sb, s->chars + start, at - start);
        isk_sb_append(&sb, to->chars, to->length);
        start = at + from->length;
    }
    *out = take_builder(vm, &sb);
    return true;
}

static bool bi_find(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 3, "find")) return false;
    if (!want_string(vm, args[0], "find") || !want_string(vm, args[1], "find")) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    ObjString* sub = ISK_AS_STRING(args[1]);
    int64_t start = 0;
    if (argc == 3 && !to_int(vm, args[2], &start)) return false;
    if (start < 0) start = 0;
    *out = ISK_INT(index_substring(s->chars, s->length, sub->chars, sub->length, (int)start));
    return true;
}

static bool bi_upper(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "upper")) return false;
    if (!want_string(vm, args[0], "upper")) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    char* chars = (char*)malloc((size_t)s->length + 1);
    for (int i = 0; i < s->length; i++) chars[i] = (char)toupper((unsigned char)s->chars[i]);
    chars[s->length] = '\0';
    *out = ISK_OBJ(isk_string_take(vm, chars, s->length));
    return true;
}

static bool bi_lower(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "lower")) return false;
    if (!want_string(vm, args[0], "lower")) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    char* chars = (char*)malloc((size_t)s->length + 1);
    for (int i = 0; i < s->length; i++) chars[i] = (char)tolower((unsigned char)s->chars[i]);
    chars[s->length] = '\0';
    *out = ISK_OBJ(isk_string_take(vm, chars, s->length));
    return true;
}

static bool bi_trim(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "trim")) return false;
    if (!want_string(vm, args[0], "trim")) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    int start = 0, end = s->length;
    while (start < end && isspace((unsigned char)s->chars[start])) start++;
    while (end > start && isspace((unsigned char)s->chars[end - 1])) end--;
    *out = ISK_OBJ(isk_string_new(vm, s->chars + start, end - start));
    return true;
}

/* ---------------- ranges + math ---------------- */

static bool bi_range(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 3, "range")) return false;
    int64_t start = 0, stop = 0, step = 1;
    if (argc == 1) {
        if (!to_int(vm, args[0], &stop)) return false;
    } else {
        if (!to_int(vm, args[0], &start) || !to_int(vm, args[1], &stop)) return false;
        if (argc == 3 && !to_int(vm, args[2], &step)) return false;
    }
    if (step == 0) return isk_vm_runtime_error(vm, "range() step cannot be zero");
    *out = ISK_OBJ(isk_range_new(vm, start, stop, step));
    return true;
}

static bool bi_abs(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "abs")) return false;
    if (ISK_IS_INT(args[0])) {
        int64_t v = ISK_AS_INT(args[0]);
        *out = ISK_INT(v < 0 ? (int64_t)(0 - (uint64_t)v) : v);
        return true;
    }
    if (ISK_IS_FLOAT(args[0])) { *out = ISK_FLOAT(fabs(ISK_AS_FLOAT(args[0]))); return true; }
    return isk_vm_runtime_error(vm, "abs() expects a number");
}

static bool bi_minmax(VM* vm, int argc, Value* args, Value* out, bool is_min) {
    if (argc < 1) return isk_vm_runtime_error(vm, "%s() expects at least one argument", is_min ? "min" : "max");
    Value best;
    int count = argc;
    Value* values = args;
    if (argc == 1 && args[0].type == VAL_OBJ && ISK_AS_OBJ(args[0])->type == OBJ_LIST) {
        ObjList* list = ISK_AS_LIST(args[0]);
        if (list->count == 0) return isk_vm_runtime_error(vm, "%s() of empty list", is_min ? "min" : "max");
        best = list->items[0];
        values = list->items;
        count = list->count;
    } else {
        best = args[0];
    }
    for (int i = 1; i < count; i++) {
        int cmp;
        if (!sort_value(vm, values[i], best, &cmp)) return false;
        if (is_min ? cmp < 0 : cmp > 0) best = values[i];
    }
    *out = best;
    return true;
}

static bool bi_min(VM* vm, int argc, Value* args, Value* out) { return bi_minmax(vm, argc, args, out, true); }
static bool bi_max(VM* vm, int argc, Value* args, Value* out) { return bi_minmax(vm, argc, args, out, false); }

static bool bi_floor(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "floor")) return false;
    double v;
    if (!to_float(vm, args[0], &v)) return false;
    *out = ISK_INT((int64_t)floor(v));
    return true;
}

static bool bi_ceil(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "ceil")) return false;
    double v;
    if (!to_float(vm, args[0], &v)) return false;
    *out = ISK_INT((int64_t)ceil(v));
    return true;
}

static bool bi_round(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "round")) return false;
    double v;
    if (!to_float(vm, args[0], &v)) return false;
    *out = ISK_INT((int64_t)(v < 0 ? ceil(v - 0.5) : floor(v + 0.5)));
    return true;
}

static bool bi_math1(VM* vm, int argc, Value* args, Value* out, const char* name, double (*fn)(double)) {
    if (!want(vm, argc, 1, 1, name)) return false;
    double v;
    if (!to_float(vm, args[0], &v)) return false;
    *out = ISK_FLOAT(fn(v));
    return true;
}

static bool bi_sqrt(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "sqrt", sqrt); }
static bool bi_sin(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "sin", sin); }
static bool bi_cos(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "cos", cos); }
static bool bi_tan(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "tan", tan); }
static bool bi_log(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "log", log); }
static bool bi_exp(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "exp", exp); }

static bool bi_pow(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "pow")) return false;
    double x, y;
    if (!to_float(vm, args[0], &x) || !to_float(vm, args[1], &y)) return false;
    *out = ISK_FLOAT(pow(x, y));
    return true;
}

static bool bi_atan2(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "atan2")) return false;
    double y, x;
    if (!to_float(vm, args[0], &y) || !to_float(vm, args[1], &x)) return false;
    *out = ISK_FLOAT(atan2(y, x));
    return true;
}

/* ---------------- random + time + io ---------------- */

static bool bi_rand(VM* vm, int argc, Value* args, Value* out) {
    (void)args;
    if (!want(vm, argc, 0, 0, "rand")) return false;
    *out = ISK_FLOAT((double)rand() / (double)RAND_MAX);
    return true;
}

static bool bi_randint(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "randint")) return false;
    int64_t a, b;
    if (!to_int(vm, args[0], &a) || !to_int(vm, args[1], &b)) return false;
    if (a > b) { int64_t t = a; a = b; b = t; }
    uint64_t span = (uint64_t)(b - a) + 1;
    *out = ISK_INT(a + (int64_t)((uint64_t)rand() % span));
    return true;
}

static bool bi_seed(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "seed")) return false;
    int64_t v;
    if (!to_int(vm, args[0], &v)) return false;
    srand((unsigned)v);
    *out = ISK_NIL;
    return true;
}

static bool bi_clock(VM* vm, int argc, Value* args, Value* out) {
    (void)args;
    if (!want(vm, argc, 0, 0, "clock")) return false;
    *out = ISK_FLOAT((double)clock() / (double)CLOCKS_PER_SEC);
    return true;
}

static bool bi_time(VM* vm, int argc, Value* args, Value* out) {
    (void)args;
    if (!want(vm, argc, 0, 0, "time")) return false;
    *out = ISK_FLOAT((double)time(NULL));
    return true;
}

static bool bi_input(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 0, 1, "input")) return false;
    if (argc == 1) {
        if (!want_string(vm, args[0], "input")) return false;
        fwrite(ISK_AS_STRING(args[0])->chars, 1, (size_t)ISK_AS_STRING(args[0])->length, stdout);
        fflush(stdout);
    }
    char buffer[4096];
    if (!fgets(buffer, sizeof(buffer), stdin)) { *out = ISK_NIL; return true; }
    int len = (int)strlen(buffer);
    while (len > 0 && (buffer[len - 1] == '\n' || buffer[len - 1] == '\r')) len--;
    *out = ISK_OBJ(isk_string_new(vm, buffer, len));
    return true;
}

static bool bi_read_file(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "read_file")) return false;
    if (!want_string(vm, args[0], "read_file")) return false;
    const char* path = ISK_AS_STRING(args[0])->chars;
    FILE* f = fopen(path, "rb");
    if (!f) return isk_vm_runtime_error(vm, "cannot open '%s'", path);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0) { fclose(f); return isk_vm_runtime_error(vm, "cannot read '%s'", path); }
    char* data = (char*)malloc((size_t)size + 1);
    size_t got = fread(data, 1, (size_t)size, f);
    fclose(f);
    data[got] = '\0';
    *out = ISK_OBJ(isk_string_take(vm, data, (int)got));
    return true;
}

static bool bi_write_file(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "write_file")) return false;
    if (!want_string(vm, args[0], "write_file") || !want_string(vm, args[1], "write_file")) return false;
    const char* path = ISK_AS_STRING(args[0])->chars;
    ObjString* text = ISK_AS_STRING(args[1]);
    FILE* f = fopen(path, "wb");
    if (!f) return isk_vm_runtime_error(vm, "cannot write '%s'", path);
    fwrite(text->chars, 1, (size_t)text->length, f);
    fclose(f);
    *out = ISK_BOOL(true);
    return true;
}

/* ---------------- misc ---------------- */

static bool bi_assert(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 2, "assert")) return false;
    if (!isk_is_truthy(args[0])) {
        if (argc == 2) {
            ObjString* msg = isk_value_to_string(vm, args[1]);
            return isk_vm_runtime_error(vm, "assertion failed: %s", msg->chars);
        }
        return isk_vm_runtime_error(vm, "assertion failed");
    }
    *out = ISK_NIL;
    return true;
}

static bool bi_error(VM* vm, int argc, Value* args, Value* out) {
    (void)out;
    if (!want(vm, argc, 1, 1, "error")) return false;
    ObjString* msg = isk_value_to_string(vm, args[0]);
    return isk_vm_runtime_error(vm, "%s", msg->chars);
}

static bool bi_exit(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)out;
    int64_t code = 0;
    if (argc >= 1) {
        if (ISK_IS_INT(args[0])) code = ISK_AS_INT(args[0]);
        else if (ISK_IS_BOOL(args[0])) code = ISK_AS_BOOL(args[0]) ? 0 : 1;
    }
    exit((int)code);
}

static bool bi_chr(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "chr")) return false;
    int64_t code;
    if (!to_int(vm, args[0], &code)) return false;
    char buffer[5];
    int len = 0;
    uint32_t cp = (uint32_t)code;
    if (cp <= 0x7f) buffer[len++] = (char)cp;
    else if (cp <= 0x7ff) {
        buffer[len++] = (char)(0xc0 | (cp >> 6));
        buffer[len++] = (char)(0x80 | (cp & 0x3f));
    } else if (cp <= 0xffff) {
        buffer[len++] = (char)(0xe0 | (cp >> 12));
        buffer[len++] = (char)(0x80 | ((cp >> 6) & 0x3f));
        buffer[len++] = (char)(0x80 | (cp & 0x3f));
    } else {
        buffer[len++] = (char)(0xf0 | (cp >> 18));
        buffer[len++] = (char)(0x80 | ((cp >> 12) & 0x3f));
        buffer[len++] = (char)(0x80 | ((cp >> 6) & 0x3f));
        buffer[len++] = (char)(0x80 | (cp & 0x3f));
    }
    *out = ISK_OBJ(isk_string_new(vm, buffer, len));
    return true;
}

static bool bi_ord(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "ord")) return false;
    if (!want_string(vm, args[0], "ord")) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    if (s->length == 0) return isk_vm_runtime_error(vm, "ord() of empty string");
    *out = ISK_INT((unsigned char)s->chars[0]);
    return true;
}

static bool bi_gc(VM* vm, int argc, Value* args, Value* out) {
    (void)args;
    if (!want(vm, argc, 0, 0, "gc")) return false;
    isk_gc(vm);
    *out = ISK_NIL;
    return true;
}

/* ---------------- C standard library extras ---------------- */

static bool bi_getenv(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "getenv")) return false;
    if (!want_string(vm, args[0], "getenv")) return false;
    const char* v = getenv(ISK_AS_STRING(args[0])->chars);
    if (!v) { *out = ISK_NIL; return true; }
    *out = ISK_OBJ(isk_string_new(vm, v, (int)strlen(v)));
    return true;
}

static bool bi_system(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "system")) return false;
    if (!want_string(vm, args[0], "system")) return false;
    *out = ISK_INT((int64_t)system(ISK_AS_STRING(args[0])->chars));
    return true;
}

static bool bi_puts(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "puts")) return false;
    if (!want_string(vm, args[0], "puts")) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    fwrite(s->chars, 1, (size_t)s->length, stdout);
    fputc('\n', stdout);
    fflush(stdout);
    *out = ISK_NIL;
    return true;
}

static bool bi_putchar(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "putchar")) return false;
    int64_t code;
    if (!to_int(vm, args[0], &code)) return false;
    *out = ISK_INT((int64_t)fputc((int)code, stdout));
    fflush(stdout);
    return true;
}

static bool bi_getchar(VM* vm, int argc, Value* args, Value* out) {
    (void)args;
    if (!want(vm, argc, 0, 0, "getchar")) return false;
    *out = ISK_INT((int64_t)getchar());
    return true;
}

static bool char_code(VM* vm, Value value, int* out) {
    if (value.type == VAL_INT) { *out = (int)ISK_AS_INT(value); return true; }
    if (value.type == VAL_OBJ && ISK_AS_OBJ(value)->type == OBJ_STRING) {
        ObjString* s = ISK_AS_STRING(value);
        if (s->length == 0) return isk_vm_runtime_error(vm, "expected a character");
        *out = (unsigned char)s->chars[0];
        return true;
    }
    return isk_vm_runtime_error(vm, "expected a character code or string");
}

static int isk_isalpha(int c) { return isalpha(c); }
static int isk_isdigit(int c) { return isdigit(c); }
static int isk_isalnum(int c) { return isalnum(c); }
static int isk_isspace(int c) { return isspace(c); }
static int isk_isupper(int c) { return isupper(c); }
static int isk_islower(int c) { return islower(c); }

static bool bi_ctype(VM* vm, int argc, Value* args, Value* out, const char* name, int (*fn)(int)) {
    if (!want(vm, argc, 1, 1, name)) return false;
    int c;
    if (!char_code(vm, args[0], &c)) return false;
    *out = ISK_BOOL(fn(c) != 0);
    return true;
}

static bool bi_isalpha(VM* vm, int argc, Value* args, Value* out) { return bi_ctype(vm, argc, args, out, "isalpha", isk_isalpha); }
static bool bi_isdigit(VM* vm, int argc, Value* args, Value* out) { return bi_ctype(vm, argc, args, out, "isdigit", isk_isdigit); }
static bool bi_isalnum(VM* vm, int argc, Value* args, Value* out) { return bi_ctype(vm, argc, args, out, "isalnum", isk_isalnum); }
static bool bi_isspace(VM* vm, int argc, Value* args, Value* out) { return bi_ctype(vm, argc, args, out, "isspace", isk_isspace); }
static bool bi_isupper(VM* vm, int argc, Value* args, Value* out) { return bi_ctype(vm, argc, args, out, "isupper", isk_isupper); }
static bool bi_islower(VM* vm, int argc, Value* args, Value* out) { return bi_ctype(vm, argc, args, out, "islower", isk_islower); }

static bool bi_toupper(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "toupper")) return false;
    int c;
    if (!char_code(vm, args[0], &c)) return false;
    *out = ISK_INT((int64_t)toupper(c));
    return true;
}

static bool bi_tolower(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "tolower")) return false;
    int c;
    if (!char_code(vm, args[0], &c)) return false;
    *out = ISK_INT((int64_t)tolower(c));
    return true;
}

static bool bi_strcmp(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "strcmp")) return false;
    if (!want_string(vm, args[0], "strcmp") || !want_string(vm, args[1], "strcmp")) return false;
    int r = strcmp(ISK_AS_STRING(args[0])->chars, ISK_AS_STRING(args[1])->chars);
    *out = ISK_INT(r < 0 ? -1 : (r > 0 ? 1 : 0));
    return true;
}

static bool bi_strncmp(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 3, 3, "strncmp")) return false;
    if (!want_string(vm, args[0], "strncmp") || !want_string(vm, args[1], "strncmp")) return false;
    int64_t n;
    if (!to_int(vm, args[2], &n)) return false;
    int r = strncmp(ISK_AS_STRING(args[0])->chars, ISK_AS_STRING(args[1])->chars, (size_t)(n < 0 ? 0 : n));
    *out = ISK_INT(r < 0 ? -1 : (r > 0 ? 1 : 0));
    return true;
}

static bool bi_strchr(VM* vm, int argc, Value* args, Value* out, const char* name, bool last) {
    if (!want(vm, argc, 2, 2, name)) return false;
    if (!want_string(vm, args[0], name)) return false;
    int c;
    if (!char_code(vm, args[1], &c)) return false;
    ObjString* s = ISK_AS_STRING(args[0]);
    const char* p = last ? strrchr(s->chars, c) : strchr(s->chars, c);
    *out = ISK_INT(p ? (int64_t)(p - s->chars) : -1);
    return true;
}

static bool bi_strchr_call(VM* vm, int argc, Value* args, Value* out) { return bi_strchr(vm, argc, args, out, "strchr", false); }
static bool bi_strrchr_call(VM* vm, int argc, Value* args, Value* out) { return bi_strchr(vm, argc, args, out, "strrchr", true); }

static bool bi_strstr(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "strstr")) return false;
    if (!want_string(vm, args[0], "strstr") || !want_string(vm, args[1], "strstr")) return false;
    ObjString* hay = ISK_AS_STRING(args[0]);
    const char* p = strstr(hay->chars, ISK_AS_STRING(args[1])->chars);
    *out = ISK_INT(p ? (int64_t)(p - hay->chars) : -1);
    return true;
}

static bool bi_fmod(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "fmod")) return false;
    double x, y;
    if (!to_float(vm, args[0], &x) || !to_float(vm, args[1], &y)) return false;
    *out = ISK_FLOAT(fmod(x, y));
    return true;
}

static bool bi_hypot(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 2, 2, "hypot")) return false;
    double x, y;
    if (!to_float(vm, args[0], &x) || !to_float(vm, args[1], &y)) return false;
    *out = ISK_FLOAT(hypot(x, y));
    return true;
}

static bool bi_isnan(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "isnan")) return false;
    double x;
    if (!to_float(vm, args[0], &x)) return false;
    *out = ISK_BOOL(isnan(x) != 0);
    return true;
}

static bool bi_isinf(VM* vm, int argc, Value* args, Value* out) {
    if (!want(vm, argc, 1, 1, "isinf")) return false;
    double x;
    if (!to_float(vm, args[0], &x)) return false;
    *out = ISK_BOOL(isinf(x) != 0);
    return true;
}

static bool bi_asin(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "asin", asin); }
static bool bi_acos(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "acos", acos); }
static bool bi_atan(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "atan", atan); }
static bool bi_sinh(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "sinh", sinh); }
static bool bi_cosh(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "cosh", cosh); }
static bool bi_tanh(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "tanh", tanh); }
static bool bi_log10(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "log10", log10); }
static bool bi_log2(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "log2", log2); }
static bool bi_trunc(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "trunc", trunc); }
static bool bi_cbrt(VM* vm, int argc, Value* args, Value* out) { return bi_math1(vm, argc, args, out, "cbrt", cbrt); }

void isk_install_builtins(VM* vm) {
    isk_define_native(vm, "print", bi_print, -1);
    isk_define_native(vm, "write", bi_write, -1);
    isk_define_native(vm, "str", bi_str, 1);
    isk_define_native(vm, "int", bi_int, 1);
    isk_define_native(vm, "float", bi_float, 1);
    isk_define_native(vm, "bool", bi_bool, 1);
    isk_define_native(vm, "type", bi_type, 1);
    isk_define_native(vm, "len", bi_len, 1);
    isk_define_native(vm, "push", bi_push, 2);
    isk_define_native(vm, "pop", bi_pop, -1);
    isk_define_native(vm, "insert", bi_insert, 3);
    isk_define_native(vm, "remove", bi_remove, 2);
    isk_define_native(vm, "sort", bi_sort, 1);
    isk_define_native(vm, "reverse", bi_reverse, 1);
    isk_define_native(vm, "slice", bi_slice, -1);
    isk_define_native(vm, "list", bi_list, 1);
    isk_define_native(vm, "sum", bi_sum, 1);
    isk_define_native(vm, "keys", bi_keys, 1);
    isk_define_native(vm, "values", bi_values, 1);
    isk_define_native(vm, "has", bi_has, 2);
    isk_define_native(vm, "contains", bi_has, 2);
    isk_define_native(vm, "map_delete", bi_map_delete, 2);
    isk_define_native(vm, "split", bi_split, -1);
    isk_define_native(vm, "join", bi_join, -1);
    isk_define_native(vm, "replace", bi_replace, 3);
    isk_define_native(vm, "find", bi_find, -1);
    isk_define_native(vm, "upper", bi_upper, 1);
    isk_define_native(vm, "lower", bi_lower, 1);
    isk_define_native(vm, "trim", bi_trim, 1);
    isk_define_native(vm, "range", bi_range, -1);
    isk_define_native(vm, "abs", bi_abs, 1);
    isk_define_native(vm, "min", bi_min, -1);
    isk_define_native(vm, "max", bi_max, -1);
    isk_define_native(vm, "floor", bi_floor, 1);
    isk_define_native(vm, "ceil", bi_ceil, 1);
    isk_define_native(vm, "round", bi_round, 1);
    isk_define_native(vm, "sqrt", bi_sqrt, 1);
    isk_define_native(vm, "pow", bi_pow, 2);
    isk_define_native(vm, "sin", bi_sin, 1);
    isk_define_native(vm, "cos", bi_cos, 1);
    isk_define_native(vm, "tan", bi_tan, 1);
    isk_define_native(vm, "atan2", bi_atan2, 2);
    isk_define_native(vm, "log", bi_log, 1);
    isk_define_native(vm, "exp", bi_exp, 1);
    isk_define_native(vm, "rand", bi_rand, 0);
    isk_define_native(vm, "randint", bi_randint, 2);
    isk_define_native(vm, "seed", bi_seed, 1);
    isk_define_native(vm, "clock", bi_clock, 0);
    isk_define_native(vm, "time", bi_time, 0);
    isk_define_native(vm, "input", bi_input, -1);
    isk_define_native(vm, "read_file", bi_read_file, 1);
    isk_define_native(vm, "write_file", bi_write_file, 2);
    isk_define_native(vm, "assert", bi_assert, -1);
    isk_define_native(vm, "error", bi_error, 1);
    isk_define_native(vm, "exit", bi_exit, -1);
    isk_define_native(vm, "chr", bi_chr, 1);
    isk_define_native(vm, "ord", bi_ord, 1);
    isk_define_native(vm, "gc", bi_gc, 0);
    isk_define_native(vm, "getenv", bi_getenv, 1);
    isk_define_native(vm, "system", bi_system, 1);
    isk_define_native(vm, "puts", bi_puts, 1);
    isk_define_native(vm, "putchar", bi_putchar, 1);
    isk_define_native(vm, "getchar", bi_getchar, 0);
    isk_define_native(vm, "isalpha", bi_isalpha, 1);
    isk_define_native(vm, "isdigit", bi_isdigit, 1);
    isk_define_native(vm, "isalnum", bi_isalnum, 1);
    isk_define_native(vm, "isspace", bi_isspace, 1);
    isk_define_native(vm, "isupper", bi_isupper, 1);
    isk_define_native(vm, "islower", bi_islower, 1);
    isk_define_native(vm, "toupper", bi_toupper, 1);
    isk_define_native(vm, "tolower", bi_tolower, 1);
    isk_define_native(vm, "strcmp", bi_strcmp, 2);
    isk_define_native(vm, "strncmp", bi_strncmp, 3);
    isk_define_native(vm, "strchr", bi_strchr_call, 2);
    isk_define_native(vm, "strrchr", bi_strrchr_call, 2);
    isk_define_native(vm, "strstr", bi_strstr, 2);
    isk_define_native(vm, "fmod", bi_fmod, 2);
    isk_define_native(vm, "hypot", bi_hypot, 2);
    isk_define_native(vm, "isnan", bi_isnan, 1);
    isk_define_native(vm, "isinf", bi_isinf, 1);
    isk_define_native(vm, "asin", bi_asin, 1);
    isk_define_native(vm, "acos", bi_acos, 1);
    isk_define_native(vm, "atan", bi_atan, 1);
    isk_define_native(vm, "sinh", bi_sinh, 1);
    isk_define_native(vm, "cosh", bi_cosh, 1);
    isk_define_native(vm, "tanh", bi_tanh, 1);
    isk_define_native(vm, "log10", bi_log10, 1);
    isk_define_native(vm, "log2", bi_log2, 1);
    isk_define_native(vm, "trunc", bi_trunc, 1);
    isk_define_native(vm, "cbrt", bi_cbrt, 1);
    isk_define_global(vm, "INT_MAX", ISK_INT(INT_MAX));
    isk_define_global(vm, "INT_MIN", ISK_INT(INT_MIN));
    isk_define_global(vm, "INT64_MAX", ISK_INT(INT64_MAX));
    isk_define_global(vm, "INT64_MIN", ISK_INT(INT64_MIN));
    isk_define_global(vm, "DBL_MAX", ISK_FLOAT(DBL_MAX));
    isk_define_global(vm, "NAN", ISK_FLOAT(NAN));
    isk_define_global(vm, "PI", ISK_FLOAT(3.14159265358979323846));
    isk_define_global(vm, "E", ISK_FLOAT(2.71828182845904523536));
    isk_define_global(vm, "TAU", ISK_FLOAT(6.28318530717958647692));
    isk_define_global(vm, "INF", ISK_FLOAT(INFINITY));
}
