// The virtual machine: interpreter loop, calls and closures, built-in functions, and the
// mark-and-sweep garbage collector.

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "kestrel.h"

void sweep_free(VM *vm, Obj *o); // object.c

// ---------------------------------------------------------------------------- stack and errors

void push(VM *vm, Value v) { *vm->sp++ = v; }
Value pop(VM *vm) { return *--vm->sp; }

static void runtime_error(VM *vm, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("runtime error: ", stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    for (int i = vm->frame_count - 1; i >= 0; i--) {
        if (vm->frame_count > 12 && i == vm->frame_count - 9) {
            fprintf(stderr, "  ... %d more calls ...\n", vm->frame_count - 11);
            i = 2;
        }
        CallFrame *f = &vm->frames[i];
        ObjFunction *fn = f->closure->function;
        size_t at = f->ip - fn->chunk.code - 1;
        fprintf(stderr, "  [line %d] in %s\n", fn->chunk.lines[at], fn->name ? fn->name->chars : "<script>");
    }
    vm->sp = vm->stack;
    vm->frame_count = 0;
    vm->open_upvalues = NULL;
}

static inline bool is_falsey(Value v) { return IS_NIL(v) || (IS_BOOL(v) && !AS_BOOL(v)); }

int global_slot(VM *vm, ObjString *name) {
    Value v;
    if (table_get(&vm->global_names, OBJ_VAL(name), &v)) return (int)AS_NUM(v);
    int slot = vm->globals.count;
    if (slot > 0xffff) {
        fprintf(stderr, "too many global variables\n");
        exit(65);
    }
    push(vm, OBJ_VAL(name));
    value_array_push(vm, &vm->globals, UNDEF_VAL);
    table_set(vm, &vm->global_names, OBJ_VAL(name), NUM_VAL(slot));
    pop(vm);
    return slot;
}

static ObjString *global_name(VM *vm, int slot) {
    Table *t = &vm->global_names;
    for (int i = 0; i < t->capacity; i++)
        if (!IS_UNDEF(t->entries[i].key) && (int)AS_NUM(t->entries[i].value) == slot) return AS_STRING(t->entries[i].key);
    return NULL;
}

// ---------------------------------------------------------------------------- garbage collector

void mark_object(VM *vm, Obj *o) {
    if (!o || o->marked) return;
    o->marked = true;
    if (vm->gray_count == vm->gray_capacity) {
        vm->gray_capacity = GROW_CAPACITY(vm->gray_capacity);
        vm->gray = realloc(vm->gray, sizeof(Obj *) * vm->gray_capacity); // not counted: must not trigger a collection
        if (!vm->gray) exit(70);
    }
    vm->gray[vm->gray_count++] = o;
}

void mark_value(VM *vm, Value v) {
    if (IS_OBJ(v)) mark_object(vm, AS_OBJ(v));
}

static void mark_table(VM *vm, Table *t) {
    for (int i = 0; i < t->capacity; i++) {
        mark_value(vm, t->entries[i].key);
        mark_value(vm, t->entries[i].value);
    }
}

static void blacken(VM *vm, Obj *o) {
    switch (o->type) {
    case OBJ_STRING:
    case OBJ_NATIVE:
        break;
    case OBJ_LIST: {
        ValueArray *a = &((ObjList *)o)->items;
        for (int i = 0; i < a->count; i++) mark_value(vm, a->items[i]);
        break;
    }
    case OBJ_MAP:
        mark_table(vm, &((ObjMap *)o)->table);
        break;
    case OBJ_FUNCTION: {
        ObjFunction *f = (ObjFunction *)o;
        mark_object(vm, (Obj *)f->name);
        for (int i = 0; i < f->chunk.constants.count; i++) mark_value(vm, f->chunk.constants.items[i]);
        break;
    }
    case OBJ_CLOSURE: {
        ObjClosure *c = (ObjClosure *)o;
        mark_object(vm, (Obj *)c->function);
        for (int i = 0; i < c->upvalue_count; i++) mark_object(vm, (Obj *)c->upvalues[i]);
        break;
    }
    case OBJ_UPVALUE:
        mark_value(vm, ((ObjUpvalue *)o)->closed);
        break;
    }
}

void collect_garbage(VM *vm) {
    // mark everything reachable from the roots
    for (Value *v = vm->stack; v < vm->sp; v++) mark_value(vm, *v);
    for (int i = 0; i < vm->frame_count; i++) mark_object(vm, (Obj *)vm->frames[i].closure);
    for (ObjUpvalue *u = vm->open_upvalues; u; u = u->next_open) mark_object(vm, (Obj *)u);
    for (int i = 0; i < vm->globals.count; i++) mark_value(vm, vm->globals.items[i]);
    mark_table(vm, &vm->global_names);
    mark_compiler_roots(vm);
    while (vm->gray_count > 0) blacken(vm, vm->gray[--vm->gray_count]);

    // the intern table must not keep strings alive by itself
    Table *t = &vm->strings;
    for (int i = 0; i < t->capacity; i++)
        if (!IS_UNDEF(t->entries[i].key) && !AS_OBJ(t->entries[i].key)->marked) table_delete(t, t->entries[i].key);

    // sweep
    Obj **link = &vm->objects;
    while (*link) {
        Obj *o = *link;
        if (o->marked) {
            o->marked = false;
            link = &o->next;
        } else {
            *link = o->next;
            sweep_free(vm, o);
        }
    }
    vm->next_gc = vm->bytes_allocated * 2;
    if (vm->next_gc < 1024 * 1024) vm->next_gc = 1024 * 1024;
    vm->collections++;
}

// ---------------------------------------------------------------------------- built-in functions

#define NATIVE(name) static bool native_##name(VM *vm, int argc, Value *args, Value *result)
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            runtime_error(vm, __VA_ARGS__);                                                                            \
            return false;                                                                                              \
        }                                                                                                              \
    } while (0)

NATIVE(print) {
    for (int i = 0; i < argc; i++) {
        if (i) fputc(' ', vm->out);
        print_value(vm->out, args[i]);
    }
    fputc('\n', vm->out);
    *result = NIL_VAL;
    return true;
}

NATIVE(len) {
    (void)argc;
    Value v = args[0];
    if (IS_STRING(v)) *result = NUM_VAL(AS_STRING(v)->length);
    else if (IS_LIST(v)) *result = NUM_VAL(AS_LIST(v)->items.count);
    else if (IS_MAP(v)) *result = NUM_VAL(AS_MAP(v)->table.live);
    else CHECK(false, "len() needs a string, list or map, not %s", type_name(v));
    return true;
}

NATIVE(push) {
    (void)argc;
    CHECK(IS_LIST(args[0]), "push() needs a list, not %s", type_name(args[0]));
    value_array_push(vm, &AS_LIST(args[0])->items, args[1]);
    *result = args[0];
    return true;
}

NATIVE(pop) {
    (void)argc;
    CHECK(IS_LIST(args[0]), "pop() needs a list, not %s", type_name(args[0]));
    ValueArray *a = &AS_LIST(args[0])->items;
    CHECK(a->count > 0, "pop() from an empty list");
    *result = a->items[--a->count];
    return true;
}

NATIVE(str) {
    (void)argc;
    *result = OBJ_VAL(value_to_string(vm, args[0]));
    return true;
}

NATIVE(num) {
    (void)argc;
    if (IS_NUM(args[0])) {
        *result = args[0];
        return true;
    }
    CHECK(IS_STRING(args[0]), "num() needs a string, not %s", type_name(args[0]));
    char *end;
    double d = strtod(AS_STRING(args[0])->chars, &end);
    *result = (end == AS_STRING(args[0])->chars || *end) ? NIL_VAL : NUM_VAL(d);
    return true;
}

NATIVE(clock) {
    (void)vm;
    (void)argc;
    (void)args;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    *result = NUM_VAL(ts.tv_sec + ts.tv_nsec * 1e-9);
    return true;
}

#define MATH1(name, expr)                                                                                              \
    NATIVE(name) {                                                                                                     \
        (void)argc;                                                                                                    \
        CHECK(IS_NUM(args[0]), #name "() needs a number, not %s", type_name(args[0]));                                \
        double x = AS_NUM(args[0]);                                                                                    \
        *result = NUM_VAL(expr);                                                                                       \
        return true;                                                                                                   \
    }
MATH1(sqrt, sqrt(x))
MATH1(floor, floor(x))
MATH1(abs, fabs(x))

NATIVE(keys) {
    (void)argc;
    CHECK(IS_MAP(args[0]), "keys() needs a map, not %s", type_name(args[0]));
    ObjList *l = new_list(vm);
    push(vm, OBJ_VAL(l));
    Table *t = &AS_MAP(args[0])->table;
    for (int i = 0; i < t->capacity; i++)
        if (!IS_UNDEF(t->entries[i].key)) value_array_push(vm, &l->items, t->entries[i].key);
    pop(vm);
    *result = OBJ_VAL(l);
    return true;
}

NATIVE(has) {
    (void)argc;
    CHECK(IS_MAP(args[0]), "has() needs a map, not %s", type_name(args[0]));
    Value v;
    *result = BOOL_VAL(table_get(&AS_MAP(args[0])->table, args[1], &v));
    return true;
}

NATIVE(remove) {
    (void)argc;
    CHECK(IS_MAP(args[0]), "remove() needs a map, not %s", type_name(args[0]));
    *result = BOOL_VAL(table_delete(&AS_MAP(args[0])->table, args[1]));
    return true;
}

NATIVE(type) {
    (void)argc;
    const char *n = type_name(args[0]);
    *result = OBJ_VAL(copy_string(vm, n, (int)strlen(n)));
    return true;
}

NATIVE(range) {
    double a = 0, b;
    if (argc == 1) {
        CHECK(IS_NUM(args[0]), "range() needs numbers");
        b = AS_NUM(args[0]);
    } else {
        CHECK(argc == 2 && IS_NUM(args[0]) && IS_NUM(args[1]), "range() needs one or two numbers");
        a = AS_NUM(args[0]);
        b = AS_NUM(args[1]);
    }
    ObjList *l = new_list(vm);
    push(vm, OBJ_VAL(l));
    for (double x = a; x < b; x++) value_array_push(vm, &l->items, NUM_VAL(x));
    pop(vm);
    *result = OBJ_VAL(l);
    return true;
}

NATIVE(assert) {
    if (is_falsey(args[0])) {
        if (argc > 1) {
            ObjString *m = value_to_string(vm, args[1]);
            runtime_error(vm, "assertion failed: %s", m->chars);
        } else {
            runtime_error(vm, "assertion failed");
        }
        return false;
    }
    *result = NIL_VAL;
    return true;
}

NATIVE(join) {
    CHECK(IS_LIST(args[0]), "join() needs a list, not %s", type_name(args[0]));
    const char *sep = "";
    int seplen = 0;
    if (argc > 1) {
        CHECK(IS_STRING(args[1]), "join() separator must be a string");
        sep = AS_STRING(args[1])->chars;
        seplen = AS_STRING(args[1])->length;
    }
    ValueArray *a = &AS_LIST(args[0])->items;
    size_t cap = 64, n = 0;
    char *buf = malloc(cap);
    for (int i = 0; i < a->count; i++) {
        ObjString *s = value_to_string(vm, a->items[i]);
        size_t need = n + s->length + seplen + 1;
        if (need > cap) {
            while (need > cap) cap *= 2;
            buf = realloc(buf, cap);
        }
        if (i) {
            memcpy(buf + n, sep, seplen);
            n += seplen;
        }
        memcpy(buf + n, s->chars, s->length);
        n += s->length;
    }
    *result = OBJ_VAL(take_string(vm, buf, (int)n));
    return true;
}

NATIVE(slice) {
    CHECK(argc >= 2 && IS_NUM(args[1]) && (argc == 2 || IS_NUM(args[2])), "slice(seq, start[, end]) needs numbers");
    int len;
    if (IS_LIST(args[0])) len = AS_LIST(args[0])->items.count;
    else if (IS_STRING(args[0])) len = AS_STRING(args[0])->length;
    else CHECK(false, "slice() needs a list or string, not %s", type_name(args[0]));
    int a = (int)AS_NUM(args[1]), b = argc > 2 ? (int)AS_NUM(args[2]) : len;
    if (a < 0) a += len;
    if (b < 0) b += len;
    if (a < 0) a = 0;
    if (b > len) b = len;
    if (b < a) b = a;
    if (IS_STRING(args[0])) {
        *result = OBJ_VAL(copy_string(vm, AS_STRING(args[0])->chars + a, b - a));
    } else {
        ObjList *l = new_list(vm);
        push(vm, OBJ_VAL(l));
        for (int i = a; i < b; i++) value_array_push(vm, &l->items, AS_LIST(args[0])->items.items[i]);
        pop(vm);
        *result = OBJ_VAL(l);
    }
    return true;
}

static void define_native(VM *vm, const char *name, NativeFn fn, int arity) {
    ObjString *s = copy_string(vm, name, (int)strlen(name));
    push(vm, OBJ_VAL(s));
    int slot = global_slot(vm, s);
    ObjNative *n = new_native(vm, fn, arity, name);
    vm->globals.items[slot] = OBJ_VAL(n);
    pop(vm);
}

// ---------------------------------------------------------------------------- setup

void vm_init(VM *vm, Options opts) {
    memset(vm, 0, sizeof *vm);
    vm->opts = opts;
    vm->out = stdout;
    vm->stack = malloc(sizeof(Value) * STACK_MAX);
    vm->sp = vm->stack;
    vm->next_gc = 1024 * 1024;
    table_init(&vm->strings);
    table_init(&vm->global_names);
    define_native(vm, "print", native_print, -1);
    define_native(vm, "len", native_len, 1);
    define_native(vm, "push", native_push, 2);
    define_native(vm, "pop", native_pop, 1);
    define_native(vm, "str", native_str, 1);
    define_native(vm, "num", native_num, 1);
    define_native(vm, "clock", native_clock, 0);
    define_native(vm, "sqrt", native_sqrt, 1);
    define_native(vm, "floor", native_floor, 1);
    define_native(vm, "abs", native_abs, 1);
    define_native(vm, "keys", native_keys, 1);
    define_native(vm, "has", native_has, 2);
    define_native(vm, "remove", native_remove, 2);
    define_native(vm, "type", native_type, 1);
    define_native(vm, "range", native_range, -1);
    define_native(vm, "assert", native_assert, -1);
    define_native(vm, "join", native_join, -1);
    define_native(vm, "slice", native_slice, -1);
}

void vm_free(VM *vm) {
    table_free(vm, &vm->strings);
    table_free(vm, &vm->global_names);
    value_array_free(vm, &vm->globals);
    free_objects(vm);
    free(vm->gray);
    free(vm->stack);
}

// ---------------------------------------------------------------------------- closures

static ObjUpvalue *capture_upvalue(VM *vm, Value *slot) {
    ObjUpvalue *prev = NULL, *u = vm->open_upvalues;
    while (u && u->location > slot) {
        prev = u;
        u = u->next_open;
    }
    if (u && u->location == slot) return u;
    ObjUpvalue *created = new_upvalue(vm, slot);
    created->next_open = u;
    if (prev) prev->next_open = created;
    else vm->open_upvalues = created;
    return created;
}

static void close_upvalues(VM *vm, Value *last) {
    while (vm->open_upvalues && vm->open_upvalues->location >= last) {
        ObjUpvalue *u = vm->open_upvalues;
        u->closed = *u->location;
        u->location = &u->closed;
        vm->open_upvalues = u->next_open;
    }
}

// ---------------------------------------------------------------------------- interpreter

static ObjString *concat(VM *vm, ObjString *a, ObjString *b) {
    int n = a->length + b->length;
    char *buf = malloc(n + 1);
    memcpy(buf, a->chars, a->length);
    memcpy(buf + a->length, b->chars, b->length);
    return take_string(vm, buf, n);
}

static Result run(VM *vm) {
    CallFrame *frame = &vm->frames[vm->frame_count - 1];
    uint8_t *ip = frame->ip;
    Value *slots = frame->slots;
    Value *sp = vm->sp;
    Value *consts = frame->closure->function->chunk.constants.items;

#define READ_BYTE() (*ip++)
#define READ_U16() (ip += 2, (uint16_t)((ip[-2] << 8) | ip[-1]))
#define PUSH(v) (*sp++ = (v))
#define POP() (*--sp)
#define PEEK(n) (sp[-1 - (n)])
#define SAVE()                                                                                                         \
    do {                                                                                                               \
        frame->ip = ip;                                                                                                \
        vm->sp = sp;                                                                                                   \
    } while (0)
#define LOAD()                                                                                                         \
    do {                                                                                                               \
        frame = &vm->frames[vm->frame_count - 1];                                                                      \
        ip = frame->ip;                                                                                                \
        slots = frame->slots;                                                                                          \
        sp = vm->sp;                                                                                                   \
        consts = frame->closure->function->chunk.constants.items;                                                      \
    } while (0)
#define ERROR(...)                                                                                                     \
    do {                                                                                                               \
        SAVE();                                                                                                        \
        runtime_error(vm, __VA_ARGS__);                                                                                \
        return RESULT_RUNTIME_ERROR;                                                                                   \
    } while (0)
#define NUM_OPERANDS(opname)                                                                                           \
    if (!IS_NUM(PEEK(0)) || !IS_NUM(PEEK(1)))                                                                          \
    ERROR("operands of %s must be numbers, not %s and %s", opname, type_name(PEEK(1)), type_name(PEEK(0)))
#define ARITH(op, opname)                                                                                              \
    do {                                                                                                               \
        NUM_OPERANDS(opname);                                                                                          \
        double b = AS_NUM(POP());                                                                                      \
        sp[-1].as.n = AS_NUM(sp[-1]) op b;                                                                             \
    } while (0)
// comparisons work on two numbers or two strings
#define COMPARE(op, opname, out)                                                                                       \
    do {                                                                                                               \
        Value b_ = PEEK(0), a_ = PEEK(1);                                                                              \
        if (IS_NUM(a_) && IS_NUM(b_)) out = AS_NUM(a_) op AS_NUM(b_);                                                  \
        else if (IS_STRING(a_) && IS_STRING(b_)) out = strcmp(AS_STRING(a_)->chars, AS_STRING(b_)->chars) op 0;      \
        else ERROR("cannot compare %s and %s with %s", type_name(a_), type_name(b_), opname);                         \
        sp -= 2;                                                                                                       \
    } while (0)

#ifdef COMPUTED_GOTO
    static void *labels[] = {
#define X(name, n) &&L_##name,
        OPCODES(X)
#undef X
    };
#define DISPATCH() goto *labels[*ip++]
#define CASE(name) L_##name:
    DISPATCH();
#else
#define DISPATCH() continue
#define CASE(name) case OP_##name:
    for (;;) {
        switch (*ip++) {
#endif

    CASE(CONST) {
        PUSH(consts[READ_U16()]);
        DISPATCH();
    }
    CASE(NIL) {
        PUSH(NIL_VAL);
        DISPATCH();
    }
    CASE(TRUE) {
        PUSH(BOOL_VAL(true));
        DISPATCH();
    }
    CASE(FALSE) {
        PUSH(BOOL_VAL(false));
        DISPATCH();
    }
    CASE(POP) {
        sp--;
        DISPATCH();
    }
    CASE(DUP2) {
        sp[0] = sp[-2];
        sp[1] = sp[-1];
        sp += 2;
        DISPATCH();
    }
    CASE(GET_LOCAL) {
        PUSH(slots[READ_BYTE()]);
        DISPATCH();
    }
    CASE(GET_LOCAL2) {
        uint8_t a = READ_BYTE(), b = READ_BYTE();
        sp[0] = slots[a];
        sp[1] = slots[b];
        sp += 2;
        DISPATCH();
    }
    CASE(SET_LOCAL) {
        slots[READ_BYTE()] = PEEK(0);
        DISPATCH();
    }
    CASE(GET_GLOBAL) {
        int g = READ_U16();
        Value v = vm->globals.items[g];
        if (IS_UNDEF(v)) ERROR("undefined variable '%s'", global_name(vm, g)->chars);
        PUSH(v);
        DISPATCH();
    }
    CASE(SET_GLOBAL) {
        int g = READ_U16();
        if (IS_UNDEF(vm->globals.items[g])) ERROR("undefined variable '%s'", global_name(vm, g)->chars);
        vm->globals.items[g] = PEEK(0);
        DISPATCH();
    }
    CASE(DEF_GLOBAL) {
        vm->globals.items[READ_U16()] = POP();
        DISPATCH();
    }
    CASE(GET_UPVALUE) {
        PUSH(*frame->closure->upvalues[READ_BYTE()]->location);
        DISPATCH();
    }
    CASE(SET_UPVALUE) {
        *frame->closure->upvalues[READ_BYTE()]->location = PEEK(0);
        DISPATCH();
    }
    CASE(CLOSE_UPVALUE) {
        close_upvalues(vm, sp - 1);
        sp--;
        DISPATCH();
    }
    CASE(EQ) {
        Value b = POP();
        sp[-1] = BOOL_VAL(values_equal(sp[-1], b));
        DISPATCH();
    }
    CASE(NE) {
        Value b = POP();
        sp[-1] = BOOL_VAL(!values_equal(sp[-1], b));
        DISPATCH();
    }
    CASE(LT) {
        bool r;
        COMPARE(<, "<", r);
        PUSH(BOOL_VAL(r));
        DISPATCH();
    }
    CASE(LE) {
        bool r;
        COMPARE(<=, "<=", r);
        PUSH(BOOL_VAL(r));
        DISPATCH();
    }
    CASE(GT) {
        bool r;
        COMPARE(>, ">", r);
        PUSH(BOOL_VAL(r));
        DISPATCH();
    }
    CASE(GE) {
        bool r;
        COMPARE(>=, ">=", r);
        PUSH(BOOL_VAL(r));
        DISPATCH();
    }
    CASE(ADD) {
        Value b = PEEK(0), a = PEEK(1);
        if (IS_NUM(a) && IS_NUM(b)) {
            sp--;
            sp[-1].as.n = AS_NUM(a) + AS_NUM(b);
        } else if (IS_STRING(a) && IS_STRING(b)) {
            SAVE();
            ObjString *s = concat(vm, AS_STRING(a), AS_STRING(b)); // operands stay on the stack: GC-safe
            sp -= 2;
            PUSH(OBJ_VAL(s));
        } else if (IS_LIST(a) && IS_LIST(b)) {
            SAVE();
            ObjList *l = new_list(vm);
            vm->sp = sp + 1;
            sp[0] = OBJ_VAL(l);
            for (int i = 0; i < AS_LIST(a)->items.count; i++) value_array_push(vm, &l->items, AS_LIST(a)->items.items[i]);
            for (int i = 0; i < AS_LIST(b)->items.count; i++) value_array_push(vm, &l->items, AS_LIST(b)->items.items[i]);
            sp -= 2;
            PUSH(OBJ_VAL(l));
        } else {
            ERROR("cannot add %s and %s", type_name(a), type_name(b));
        }
        DISPATCH();
    }
    CASE(ADD_CONST) {
        Value b = consts[READ_U16()];
        if (IS_NUM(PEEK(0))) {
            sp[-1].as.n += AS_NUM(b);
        } else {
            ERROR("cannot add %s and %s", type_name(PEEK(0)), type_name(b));
        }
        DISPATCH();
    }
    CASE(SUB_CONST) {
        Value b = consts[READ_U16()];
        if (IS_NUM(PEEK(0))) sp[-1].as.n -= AS_NUM(b);
        else ERROR("operands of - must be numbers, not %s and number", type_name(PEEK(0)));
        DISPATCH();
    }
    CASE(SUB) {
        ARITH(-, "-");
        DISPATCH();
    }
    CASE(MUL) {
        ARITH(*, "*");
        DISPATCH();
    }
    CASE(DIV) {
        ARITH(/, "/");
        DISPATCH();
    }
    CASE(MOD) {
        NUM_OPERANDS("%");
        double b = AS_NUM(POP());
        double a = AS_NUM(sp[-1]);
        // whole numbers (the usual case) take an integer fast path; fmod is much slower
        if (a == (int64_t)a && b == (int64_t)b && b != 0 && fabs(a) < 9e15 && fabs(b) < 9e15) {
            int64_t m = (int64_t)a % (int64_t)b;
            if (m != 0 && ((m < 0) != (b < 0))) m += (int64_t)b;
            sp[-1].as.n = (double)m;
            DISPATCH();
        }
        double m = fmod(a, b);
        if (m != 0 && ((m < 0) != (b < 0))) m += b; // result takes the sign of the divisor
        sp[-1].as.n = m;
        DISPATCH();
    }
    CASE(NEG) {
        if (!IS_NUM(PEEK(0))) ERROR("cannot negate %s", type_name(PEEK(0)));
        sp[-1].as.n = -AS_NUM(sp[-1]);
        DISPATCH();
    }
    CASE(NOT) {
        sp[-1] = BOOL_VAL(is_falsey(sp[-1]));
        DISPATCH();
    }
    CASE(JUMP) {
        uint16_t off = READ_U16();
        ip += off;
        DISPATCH();
    }
    CASE(JUMP_IF_FALSE) {
        uint16_t off = READ_U16();
        if (is_falsey(POP())) ip += off;
        DISPATCH();
    }
    CASE(JUMP_IF_FALSE_OR_POP) {
        uint16_t off = READ_U16();
        if (is_falsey(PEEK(0))) ip += off;
        else sp--;
        DISPATCH();
    }
    CASE(JUMP_IF_TRUE_OR_POP) {
        uint16_t off = READ_U16();
        if (!is_falsey(PEEK(0))) ip += off;
        else sp--;
        DISPATCH();
    }
#define FUSED_JUMP(name, op, opname)                                                                                   \
    CASE(name) {                                                                                                       \
        uint16_t off = READ_U16();                                                                                     \
        bool r;                                                                                                        \
        COMPARE(op, opname, r);                                                                                        \
        if (!r) ip += off;                                                                                             \
        DISPATCH();                                                                                                    \
    }
    FUSED_JUMP(JUMP_IF_NOT_LT, <, "<")
    FUSED_JUMP(JUMP_IF_NOT_LE, <=, "<=")
    FUSED_JUMP(JUMP_IF_NOT_GT, >, ">")
    FUSED_JUMP(JUMP_IF_NOT_GE, >=, ">=")
    CASE(JUMP_IF_NOT_EQ) {
        uint16_t off = READ_U16();
        sp -= 2;
        if (!values_equal(sp[0], sp[1])) ip += off;
        DISPATCH();
    }
    CASE(JUMP_IF_NOT_NE) {
        uint16_t off = READ_U16();
        sp -= 2;
        if (values_equal(sp[0], sp[1])) ip += off;
        DISPATCH();
    }
    CASE(LOOP) {
        uint16_t off = READ_U16();
        ip -= off;
        DISPATCH();
    }
    CASE(CALL) {
        int argc = READ_BYTE();
        Value callee = PEEK(argc);
        if (IS_CLOSURE(callee)) {
            ObjClosure *c = AS_CLOSURE(callee);
            if (argc != c->function->arity)
                ERROR("%s() takes %d argument%s but got %d", c->function->name ? c->function->name->chars : "function",
                      c->function->arity, c->function->arity == 1 ? "" : "s", argc);
            if (vm->frame_count == FRAMES_MAX) ERROR("stack overflow (too much recursion)");
            frame->ip = ip;
            frame = &vm->frames[vm->frame_count++];
            frame->closure = c;
            frame->ip = c->function->chunk.code;
            frame->slots = slots = sp - argc - 1;
            ip = frame->ip;
            consts = c->function->chunk.constants.items;
        } else if (IS_OBJ(callee) && OBJ_TYPE(callee) == OBJ_NATIVE) {
            ObjNative *n = AS_NATIVE(callee);
            if (n->arity >= 0 && argc != n->arity)
                ERROR("%s() takes %d argument%s but got %d", n->name, n->arity, n->arity == 1 ? "" : "s", argc);
            SAVE();
            Value result;
            if (!n->fn(vm, argc, sp - argc, &result)) return RESULT_RUNTIME_ERROR;
            sp -= argc + 1;
            PUSH(result);
        } else {
            ERROR("cannot call %s", type_name(callee));
        }
        DISPATCH();
    }
    CASE(RETURN) {
        Value result = POP();
        close_upvalues(vm, slots);
        vm->frame_count--;
        if (vm->frame_count == 0) {
            vm->sp = vm->stack;
            return RESULT_OK;
        }
        sp = slots;
        PUSH(result);
        frame = &vm->frames[vm->frame_count - 1];
        ip = frame->ip;
        slots = frame->slots;
        consts = frame->closure->function->chunk.constants.items;
        DISPATCH();
    }
    CASE(CLOSURE) {
        ObjFunction *f = AS_FUNCTION(consts[READ_U16()]);
        SAVE();
        ObjClosure *c = new_closure(vm, f);
        PUSH(OBJ_VAL(c));
        for (int i = 0; i < c->upvalue_count; i++) {
            uint8_t is_local = READ_BYTE(), index = READ_BYTE();
            vm->sp = sp;
            c->upvalues[i] = is_local ? capture_upvalue(vm, slots + index) : frame->closure->upvalues[index];
        }
        DISPATCH();
    }
    CASE(LIST) {
        int n = READ_U16();
        SAVE();
        ObjList *l = new_list(vm);
        sp[0] = OBJ_VAL(l); // keep it reachable while the array grows
        vm->sp = sp + 1;
        if (n > 0) { // exactly the size needed
            l->items.items = reallocate(vm, NULL, 0, sizeof(Value) * n);
            l->items.capacity = n;
        }
        for (int i = 0; i < n; i++) value_array_push(vm, &l->items, sp[i - n]);
        sp -= n;
        PUSH(OBJ_VAL(l));
        DISPATCH();
    }
    CASE(MAP) {
        int n = READ_U16();
        SAVE();
        ObjMap *m = new_map(vm);
        sp[0] = OBJ_VAL(m);
        vm->sp = sp + 1;
        for (int i = 0; i < n; i++) table_set(vm, &m->table, sp[2 * (i - n)], sp[2 * (i - n) + 1]);
        sp -= 2 * n;
        PUSH(OBJ_VAL(m));
        DISPATCH();
    }
    CASE(INDEX_GET) {
        Value key = PEEK(0), obj = PEEK(1);
        if (IS_LIST(obj)) {
            if (!IS_NUM(key)) ERROR("list index must be a number, not %s", type_name(key));
            ValueArray *a = &AS_LIST(obj)->items;
            double d = AS_NUM(key);
            int i = (int)d;
            if (i != d) ERROR("list index must be a whole number");
            if (i < 0) i += a->count;
            if (i < 0 || i >= a->count) ERROR("list index %g out of range (length %d)", d, a->count);
            sp--;
            sp[-1] = a->items[i];
        } else if (IS_MAP(obj)) {
            Value v;
            if (!table_get(&AS_MAP(obj)->table, key, &v)) v = NIL_VAL;
            sp--;
            sp[-1] = v;
        } else if (IS_STRING(obj)) {
            if (!IS_NUM(key)) ERROR("string index must be a number, not %s", type_name(key));
            ObjString *s = AS_STRING(obj);
            int i = (int)AS_NUM(key);
            if (i < 0) i += s->length;
            if (i < 0 || i >= s->length) ERROR("string index %g out of range (length %d)", AS_NUM(key), s->length);
            SAVE();
            ObjString *c = copy_string(vm, s->chars + i, 1);
            sp--;
            sp[-1] = OBJ_VAL(c);
        } else {
            ERROR("cannot index %s", type_name(obj));
        }
        DISPATCH();
    }
    CASE(INDEX_SET) {
        Value v = PEEK(0), key = PEEK(1), obj = PEEK(2);
        if (IS_LIST(obj)) {
            if (!IS_NUM(key)) ERROR("list index must be a number, not %s", type_name(key));
            ValueArray *a = &AS_LIST(obj)->items;
            int i = (int)AS_NUM(key);
            if (i < 0) i += a->count;
            if (i < 0 || i >= a->count) ERROR("list index %g out of range (length %d)", AS_NUM(key), a->count);
            a->items[i] = v;
        } else if (IS_MAP(obj)) {
            if (IS_NIL(key)) ERROR("map keys cannot be nil");
            SAVE();
            table_set(vm, &AS_MAP(obj)->table, key, v);
        } else {
            ERROR("cannot assign into %s", type_name(obj));
        }
        sp -= 2;
        sp[-1] = v;
        DISPATCH();
    }
    CASE(FOR_ITER) {
        uint8_t slot = READ_BYTE();
        uint16_t off = READ_U16();
        Value seq = slots[slot];
        int i = (int)AS_NUM(slots[slot + 1]);
        if (IS_LIST(seq)) {
            if (i < AS_LIST(seq)->items.count) {
                PUSH(AS_LIST(seq)->items.items[i]);
                slots[slot + 1].as.n = i + 1;
            } else {
                ip += off;
            }
        } else if (IS_STRING(seq)) {
            if (i < AS_STRING(seq)->length) {
                SAVE();
                ObjString *c = copy_string(vm, AS_STRING(seq)->chars + i, 1);
                PUSH(OBJ_VAL(c));
                slots[slot + 1].as.n = i + 1;
            } else {
                ip += off;
            }
        } else if (IS_MAP(seq)) {
            Table *t = &AS_MAP(seq)->table;
            while (i < t->capacity && IS_UNDEF(t->entries[i].key)) i++;
            if (i < t->capacity) {
                PUSH(t->entries[i].key);
                slots[slot + 1].as.n = i + 1;
            } else {
                ip += off;
            }
        } else {
            ERROR("cannot loop over %s", type_name(seq));
        }
        DISPATCH();
    }
    CASE(FOR_RANGE) {
        uint8_t slot = READ_BYTE();
        uint16_t off = READ_U16();
        Value c = slots[slot], lim = slots[slot + 1];
        if (!IS_NUM(c) || !IS_NUM(lim)) ERROR("range bounds must be numbers");
        if (AS_NUM(c) < AS_NUM(lim)) {
            PUSH(c);
            slots[slot].as.n += 1;
        } else {
            ip += off;
        }
        DISPATCH();
    }

#ifndef COMPUTED_GOTO
        default:
            ERROR("bad opcode %d", ip[-1]);
        }
    }
#endif
}

Result interpret(VM *vm, const char *source) {
    ObjFunction *f = compile(vm, source);
    if (!f) return RESULT_COMPILE_ERROR;
    push(vm, OBJ_VAL(f));
    ObjClosure *c = new_closure(vm, f);
    pop(vm);
    push(vm, OBJ_VAL(c));
    CallFrame *frame = &vm->frames[vm->frame_count++];
    frame->closure = c;
    frame->ip = f->chunk.code;
    frame->slots = vm->stack;
    return run(vm);
}
