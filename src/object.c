// Values, heap objects, strings and hash tables.

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "kestrel.h"

void *reallocate(VM *vm, void *ptr, size_t old_size, size_t new_size) {
    vm->bytes_allocated += new_size - old_size;
    if (new_size > old_size) {
        if (vm->opts.gc_stress || vm->bytes_allocated > vm->next_gc) collect_garbage(vm);
    }
    if (new_size == 0) {
        free(ptr);
        return NULL;
    }
    void *p = realloc(ptr, new_size);
    if (!p) {
        fprintf(stderr, "out of memory\n");
        exit(70);
    }
    return p;
}

void value_array_push(VM *vm, ValueArray *a, Value v) {
    if (a->count == a->capacity) {
        int old = a->capacity;
        a->capacity = GROW_CAPACITY(old);
        a->items = reallocate(vm, a->items, sizeof(Value) * old, sizeof(Value) * a->capacity);
    }
    a->items[a->count++] = v;
}

void value_array_free(VM *vm, ValueArray *a) {
    FREE_ARRAY(vm, Value, a->items, a->capacity);
    a->items = NULL;
    a->count = a->capacity = 0;
}

void chunk_write(VM *vm, Chunk *c, uint8_t byte, int line) {
    if (c->count == c->capacity) {
        int old = c->capacity;
        c->capacity = GROW_CAPACITY(old);
        c->code = reallocate(vm, c->code, old, c->capacity);
        c->lines = reallocate(vm, c->lines, sizeof(int) * old, sizeof(int) * c->capacity);
    }
    c->code[c->count] = byte;
    c->lines[c->count] = line;
    c->count++;
}

int chunk_add_constant(VM *vm, Chunk *c, Value v) {
    // reuse an identical constant (numbers and interned strings compare by value)
    for (int i = 0; i < c->constants.count; i++) {
        Value k = c->constants.items[i];
        if (k.type == v.type && (IS_OBJ(v) ? AS_OBJ(k) == AS_OBJ(v) : values_equal(k, v)) &&
            !(IS_NUM(v) && signbit(AS_NUM(v)) != signbit(AS_NUM(k))))
            return i;
    }
    push(vm, v); // keep it alive if the array grows
    value_array_push(vm, &c->constants, v);
    pop(vm);
    return c->constants.count - 1;
}

static Obj *allocate_object(VM *vm, size_t size, ObjType type) {
    Obj *o = reallocate(vm, NULL, 0, size);
    o->type = type;
    o->marked = false;
    o->next = vm->objects;
    vm->objects = o;
    return o;
}

static uint32_t hash_bytes(const char *s, int n) {
    uint32_t h = 2166136261u; // FNV-1a
    for (int i = 0; i < n; i++) {
        h ^= (uint8_t)s[i];
        h *= 16777619u;
    }
    return h;
}

static ObjString *alloc_string(VM *vm, const char *chars, int length, uint32_t hash) {
    ObjString *s = (ObjString *)allocate_object(vm, sizeof(ObjString) + length + 1, OBJ_STRING);
    s->length = length;
    s->hash = hash;
    memcpy(s->chars, chars, length);
    s->chars[length] = '\0';
    push(vm, OBJ_VAL(s));
    table_set(vm, &vm->strings, OBJ_VAL(s), NIL_VAL);
    pop(vm);
    return s;
}

ObjString *copy_string(VM *vm, const char *chars, int length) {
    uint32_t h = hash_bytes(chars, length);
    ObjString *interned = table_find_string(&vm->strings, chars, length, h);
    if (interned) return interned;
    return alloc_string(vm, chars, length, h);
}

ObjString *take_string(VM *vm, char *chars, int length) {
    ObjString *s = copy_string(vm, chars, length);
    free(chars);
    return s;
}

ObjList *new_list(VM *vm) {
    ObjList *l = (ObjList *)allocate_object(vm, sizeof(ObjList), OBJ_LIST);
    l->items = (ValueArray){0, 0, NULL};
    return l;
}

ObjMap *new_map(VM *vm) {
    ObjMap *m = (ObjMap *)allocate_object(vm, sizeof(ObjMap), OBJ_MAP);
    table_init(&m->table);
    return m;
}

ObjFunction *new_function(VM *vm) {
    ObjFunction *f = (ObjFunction *)allocate_object(vm, sizeof(ObjFunction), OBJ_FUNCTION);
    f->arity = 0;
    f->upvalue_count = 0;
    f->name = NULL;
    f->chunk = (Chunk){0, 0, NULL, NULL, {0, 0, NULL}};
    return f;
}

ObjClosure *new_closure(VM *vm, ObjFunction *f) {
    ObjUpvalue **ups = ALLOCATE(vm, ObjUpvalue *, f->upvalue_count);
    for (int i = 0; i < f->upvalue_count; i++) ups[i] = NULL;
    ObjClosure *c = (ObjClosure *)allocate_object(vm, sizeof(ObjClosure), OBJ_CLOSURE);
    c->function = f;
    c->upvalues = ups;
    c->upvalue_count = f->upvalue_count;
    return c;
}

ObjUpvalue *new_upvalue(VM *vm, Value *slot) {
    ObjUpvalue *u = (ObjUpvalue *)allocate_object(vm, sizeof(ObjUpvalue), OBJ_UPVALUE);
    u->location = slot;
    u->closed = NIL_VAL;
    u->next_open = NULL;
    return u;
}

ObjNative *new_native(VM *vm, NativeFn fn, int arity, const char *name) {
    ObjNative *n = (ObjNative *)allocate_object(vm, sizeof(ObjNative), OBJ_NATIVE);
    n->fn = fn;
    n->arity = arity;
    n->name = name;
    return n;
}

static void free_object(VM *vm, Obj *o) {
    switch (o->type) {
    case OBJ_STRING: {
        ObjString *s = (ObjString *)o;
        reallocate(vm, o, sizeof(ObjString) + s->length + 1, 0);
        break;
    }
    case OBJ_LIST:
        value_array_free(vm, &((ObjList *)o)->items);
        reallocate(vm, o, sizeof(ObjList), 0);
        break;
    case OBJ_MAP:
        table_free(vm, &((ObjMap *)o)->table);
        reallocate(vm, o, sizeof(ObjMap), 0);
        break;
    case OBJ_FUNCTION: {
        ObjFunction *f = (ObjFunction *)o;
        FREE_ARRAY(vm, uint8_t, f->chunk.code, f->chunk.capacity);
        FREE_ARRAY(vm, int, f->chunk.lines, f->chunk.capacity);
        value_array_free(vm, &f->chunk.constants);
        reallocate(vm, o, sizeof(ObjFunction), 0);
        break;
    }
    case OBJ_CLOSURE: {
        ObjClosure *c = (ObjClosure *)o;
        FREE_ARRAY(vm, ObjUpvalue *, c->upvalues, c->upvalue_count);
        reallocate(vm, o, sizeof(ObjClosure), 0);
        break;
    }
    case OBJ_UPVALUE:
        reallocate(vm, o, sizeof(ObjUpvalue), 0);
        break;
    case OBJ_NATIVE:
        reallocate(vm, o, sizeof(ObjNative), 0);
        break;
    }
}

void free_objects(VM *vm) {
    Obj *o = vm->objects;
    while (o) {
        Obj *next = o->next;
        free_object(vm, o);
        o = next;
    }
    vm->objects = NULL;
}

// frees one object during a sweep (exported to the collector through this file)
void sweep_free(VM *vm, Obj *o) { free_object(vm, o); }

bool values_equal(Value a, Value b) {
    if (a.type != b.type) return false;
    switch (a.type) {
    case VAL_NIL:
    case VAL_UNDEF:
        return true;
    case VAL_BOOL:
        return AS_BOOL(a) == AS_BOOL(b);
    case VAL_NUM:
        return AS_NUM(a) == AS_NUM(b);
    case VAL_OBJ:
        return AS_OBJ(a) == AS_OBJ(b); // strings are interned, so identity is equality
    }
    return false;
}

uint32_t hash_value(Value v) {
    switch (v.type) {
    case VAL_NIL:
        return 7;
    case VAL_UNDEF:
        return 11;
    case VAL_BOOL:
        return AS_BOOL(v) ? 3 : 5;
    case VAL_NUM: {
        double d = AS_NUM(v);
        if (d == 0) d = 0; // -0 and 0 are equal, so they must hash alike
        uint64_t bits;
        memcpy(&bits, &d, 8);
        bits ^= bits >> 33;
        bits *= 0xff51afd7ed558ccdULL;
        bits ^= bits >> 33;
        return (uint32_t)bits;
    }
    case VAL_OBJ:
        if (IS_STRING(v)) return AS_STRING(v)->hash;
        return (uint32_t)((uintptr_t)AS_OBJ(v) >> 4) * 2654435761u;
    }
    return 0;
}

// ---------------------------------------------------------------------------- hash table

#define TABLE_MAX_LOAD 0.75

void table_init(Table *t) {
    t->count = t->live = t->capacity = 0;
    t->entries = NULL;
}

void table_free(VM *vm, Table *t) {
    FREE_ARRAY(vm, Entry, t->entries, t->capacity);
    table_init(t);
}

static Entry *find_entry(Entry *entries, int capacity, Value key) {
    uint32_t i = hash_value(key) & (capacity - 1);
    Entry *tomb = NULL;
    for (;;) {
        Entry *e = &entries[i];
        if (IS_UNDEF(e->key)) {
            if (IS_NIL(e->value)) return tomb ? tomb : e; // truly empty
            if (!tomb) tomb = e;                          // tombstone
        } else if (values_equal(e->key, key)) {
            return e;
        }
        i = (i + 1) & (capacity - 1);
    }
}

static void adjust_capacity(VM *vm, Table *t, int capacity) {
    Entry *entries = ALLOCATE(vm, Entry, capacity);
    for (int i = 0; i < capacity; i++) entries[i] = (Entry){UNDEF_VAL, NIL_VAL};
    t->count = 0;
    for (int i = 0; i < t->capacity; i++) {
        Entry *e = &t->entries[i];
        if (IS_UNDEF(e->key)) continue;
        Entry *d = find_entry(entries, capacity, e->key);
        *d = *e;
        t->count++;
    }
    FREE_ARRAY(vm, Entry, t->entries, t->capacity);
    t->entries = entries;
    t->capacity = capacity;
}

bool table_get(Table *t, Value key, Value *out) {
    if (t->live == 0) return false;
    Entry *e = find_entry(t->entries, t->capacity, key);
    if (IS_UNDEF(e->key)) return false;
    *out = e->value;
    return true;
}

bool table_set(VM *vm, Table *t, Value key, Value value) {
    if (t->count + 1 > t->capacity * TABLE_MAX_LOAD) adjust_capacity(vm, t, GROW_CAPACITY(t->capacity));
    Entry *e = find_entry(t->entries, t->capacity, key);
    bool is_new = IS_UNDEF(e->key);
    if (is_new) {
        if (IS_NIL(e->value)) t->count++; // reusing a tombstone does not change count
        t->live++;
    }
    e->key = key;
    e->value = value;
    return is_new;
}

bool table_delete(Table *t, Value key) {
    if (t->live == 0) return false;
    Entry *e = find_entry(t->entries, t->capacity, key);
    if (IS_UNDEF(e->key)) return false;
    e->key = UNDEF_VAL;
    e->value = BOOL_VAL(true);
    t->live--;
    return true;
}

ObjString *table_find_string(Table *t, const char *chars, int length, uint32_t hash) {
    if (t->live == 0) return NULL;
    uint32_t i = hash & (t->capacity - 1);
    for (;;) {
        Entry *e = &t->entries[i];
        if (IS_UNDEF(e->key)) {
            if (IS_NIL(e->value)) return NULL;
        } else {
            ObjString *s = AS_STRING(e->key);
            if (s->length == length && s->hash == hash && memcmp(s->chars, chars, length) == 0) return s;
        }
        i = (i + 1) & (t->capacity - 1);
    }
}

// ---------------------------------------------------------------------------- printing

static void print_number(FILE *f, double d) {
    if (d == (long long)d && fabs(d) < 1e15)
        fprintf(f, "%lld", (long long)d);
    else
        fprintf(f, "%.14g", d);
}

static void print_obj(FILE *f, Value v, int depth) {
    switch (OBJ_TYPE(v)) {
    case OBJ_STRING:
        fputs(AS_STRING(v)->chars, f);
        break;
    case OBJ_LIST: {
        ObjList *l = AS_LIST(v);
        if (depth > 8) {
            fputs("[...]", f);
            break;
        }
        fputc('[', f);
        for (int i = 0; i < l->items.count; i++) {
            if (i) fputs(", ", f);
            Value x = l->items.items[i];
            if (IS_STRING(x)) fprintf(f, "\"%s\"", AS_STRING(x)->chars);
            else if (IS_OBJ(x)) print_obj(f, x, depth + 1);
            else print_value(f, x);
        }
        fputc(']', f);
        break;
    }
    case OBJ_MAP: {
        Table *t = &AS_MAP(v)->table;
        if (depth > 8) {
            fputs("{...}", f);
            break;
        }
        fputc('{', f);
        bool first = true;
        for (int i = 0; i < t->capacity; i++) {
            Entry *e = &t->entries[i];
            if (IS_UNDEF(e->key)) continue;
            if (!first) fputs(", ", f);
            first = false;
            for (int k = 0; k < 2; k++) {
                Value x = k ? e->value : e->key;
                if (IS_STRING(x)) fprintf(f, "\"%s\"", AS_STRING(x)->chars);
                else if (IS_OBJ(x)) print_obj(f, x, depth + 1);
                else print_value(f, x);
                if (!k) fputs(": ", f);
            }
        }
        fputc('}', f);
        break;
    }
    case OBJ_FUNCTION:
        fprintf(f, "<fn %s>", AS_FUNCTION(v)->name ? AS_FUNCTION(v)->name->chars : "script");
        break;
    case OBJ_CLOSURE: {
        ObjFunction *fn = AS_CLOSURE(v)->function;
        fprintf(f, "<fn %s>", fn->name ? fn->name->chars : "anonymous");
        break;
    }
    case OBJ_UPVALUE:
        fputs("<upvalue>", f);
        break;
    case OBJ_NATIVE:
        fprintf(f, "<builtin %s>", AS_NATIVE(v)->name);
        break;
    }
}

void print_value(FILE *f, Value v) {
    switch (v.type) {
    case VAL_NIL:
        fputs("nil", f);
        break;
    case VAL_UNDEF:
        fputs("<undefined>", f);
        break;
    case VAL_BOOL:
        fputs(AS_BOOL(v) ? "true" : "false", f);
        break;
    case VAL_NUM:
        print_number(f, AS_NUM(v));
        break;
    case VAL_OBJ:
        print_obj(f, v, 0);
        break;
    }
}

const char *type_name(Value v) {
    switch (v.type) {
    case VAL_NIL:
        return "nil";
    case VAL_UNDEF:
        return "undefined";
    case VAL_BOOL:
        return "bool";
    case VAL_NUM:
        return "number";
    case VAL_OBJ:
        switch (OBJ_TYPE(v)) {
        case OBJ_STRING:
            return "string";
        case OBJ_LIST:
            return "list";
        case OBJ_MAP:
            return "map";
        case OBJ_CLOSURE:
        case OBJ_FUNCTION:
        case OBJ_NATIVE:
            return "function";
        case OBJ_UPVALUE:
            return "upvalue";
        }
    }
    return "?";
}

ObjString *value_to_string(VM *vm, Value v) {
    if (IS_STRING(v)) return AS_STRING(v);
    if (IS_NUM(v)) { // the common case, without a memory stream
        char buf[32];
        double d = AS_NUM(v);
        int n = (d == (long long)d && fabs(d) < 1e15) ? snprintf(buf, sizeof buf, "%lld", (long long)d)
                                                       : snprintf(buf, sizeof buf, "%.14g", d);
        return copy_string(vm, buf, n);
    }
    char *buf = NULL;
    size_t len = 0;
    FILE *mem = open_memstream(&buf, &len);
    print_value(mem, v);
    fclose(mem);
    return take_string(vm, buf, (int)len);
}
