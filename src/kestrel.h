// Kestrel: a small dynamically typed language with a bytecode compiler and a stack-based VM.
// All shared types live in this header.

#ifndef KESTREL_H
#define KESTREL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

// ---------------------------------------------------------------------------- values

typedef enum { VAL_NIL, VAL_BOOL, VAL_NUM, VAL_OBJ, VAL_UNDEF } ValueType;

typedef struct Obj Obj;
typedef struct ObjString ObjString;

typedef struct {
    ValueType type;
    union {
        bool b;
        double n;
        Obj *o;
    } as;
} Value;

#define NIL_VAL ((Value){VAL_NIL, {.n = 0}})
#define UNDEF_VAL ((Value){VAL_UNDEF, {.n = 0}})
#define BOOL_VAL(x) ((Value){VAL_BOOL, {.b = (x)}})
#define NUM_VAL(x) ((Value){VAL_NUM, {.n = (x)}})
#define OBJ_VAL(x) ((Value){VAL_OBJ, {.o = (Obj *)(x)}})
#define IS_NIL(v) ((v).type == VAL_NIL)
#define IS_BOOL(v) ((v).type == VAL_BOOL)
#define IS_NUM(v) ((v).type == VAL_NUM)
#define IS_OBJ(v) ((v).type == VAL_OBJ)
#define IS_UNDEF(v) ((v).type == VAL_UNDEF)
#define AS_NUM(v) ((v).as.n)
#define AS_BOOL(v) ((v).as.b)
#define AS_OBJ(v) ((v).as.o)

typedef struct {
    int count, capacity;
    Value *items;
} ValueArray;

// ---------------------------------------------------------------------------- heap objects

typedef enum { OBJ_STRING, OBJ_LIST, OBJ_MAP, OBJ_FUNCTION, OBJ_CLOSURE, OBJ_UPVALUE, OBJ_NATIVE } ObjType;

struct Obj {
    ObjType type;
    bool marked;
    Obj *next; // every object is on one list so the collector can sweep it
};

struct ObjString {
    Obj obj;
    int length;
    uint32_t hash;
    char chars[]; // NUL-terminated
};

typedef struct {
    Obj obj;
    ValueArray items;
} ObjList;

typedef struct {
    Value key;
    Value value;
} Entry;

// Open addressing with linear probing. Deleted slots are tombstones (key UNDEF, value TRUE).
typedef struct {
    int count; // live entries plus tombstones
    int live;
    int capacity;
    Entry *entries;
} Table;

typedef struct {
    Obj obj;
    Table table;
} ObjMap;

typedef struct {
    int count, capacity;
    uint8_t *code;
    int *lines;
    ValueArray constants;
} Chunk;

typedef struct {
    Obj obj;
    int arity;
    int upvalue_count;
    Chunk chunk;
    ObjString *name;
} ObjFunction;

typedef struct ObjUpvalue {
    Obj obj;
    Value *location; // points at the stack slot while open, at `closed` afterwards
    Value closed;
    struct ObjUpvalue *next_open;
} ObjUpvalue;

typedef struct {
    Obj obj;
    ObjFunction *function;
    ObjUpvalue **upvalues;
    int upvalue_count;
} ObjClosure;

typedef struct VM VM;
// Natives return false after reporting a runtime error.
typedef bool (*NativeFn)(VM *vm, int argc, Value *args, Value *result);

typedef struct {
    Obj obj;
    NativeFn fn;
    int arity; // -1 = any
    const char *name;
} ObjNative;

#define OBJ_TYPE(v) (AS_OBJ(v)->type)
#define IS_STRING(v) (IS_OBJ(v) && OBJ_TYPE(v) == OBJ_STRING)
#define IS_LIST(v) (IS_OBJ(v) && OBJ_TYPE(v) == OBJ_LIST)
#define IS_MAP(v) (IS_OBJ(v) && OBJ_TYPE(v) == OBJ_MAP)
#define IS_CLOSURE(v) (IS_OBJ(v) && OBJ_TYPE(v) == OBJ_CLOSURE)
#define AS_STRING(v) ((ObjString *)AS_OBJ(v))
#define AS_LIST(v) ((ObjList *)AS_OBJ(v))
#define AS_MAP(v) ((ObjMap *)AS_OBJ(v))
#define AS_FUNCTION(v) ((ObjFunction *)AS_OBJ(v))
#define AS_CLOSURE(v) ((ObjClosure *)AS_OBJ(v))
#define AS_NATIVE(v) ((ObjNative *)AS_OBJ(v))

// ---------------------------------------------------------------------------- bytecode

// X-macro: name, number of operand bytes (-1 = variable, see CLOSURE)
#define OPCODES(X)                                                                                                     \
    X(CONST, 2)                                                                                                        \
    X(NIL, 0)                                                                                                          \
    X(TRUE, 0)                                                                                                         \
    X(FALSE, 0)                                                                                                        \
    X(POP, 0)                                                                                                          \
    X(DUP2, 0)                                                                                                         \
    X(GET_LOCAL, 1)                                                                                                    \
    X(SET_LOCAL, 1)                                                                                                    \
    X(GET_GLOBAL, 2)                                                                                                   \
    X(SET_GLOBAL, 2)                                                                                                   \
    X(DEF_GLOBAL, 2)                                                                                                   \
    X(GET_UPVALUE, 1)                                                                                                  \
    X(SET_UPVALUE, 1)                                                                                                  \
    X(CLOSE_UPVALUE, 0)                                                                                                \
    X(EQ, 0)                                                                                                           \
    X(NE, 0)                                                                                                           \
    X(LT, 0)                                                                                                           \
    X(LE, 0)                                                                                                           \
    X(GT, 0)                                                                                                           \
    X(GE, 0)                                                                                                           \
    X(ADD, 0)                                                                                                          \
    X(SUB, 0)                                                                                                          \
    X(MUL, 0)                                                                                                          \
    X(DIV, 0)                                                                                                          \
    X(MOD, 0)                                                                                                          \
    X(NEG, 0)                                                                                                          \
    X(NOT, 0)                                                                                                          \
    X(JUMP, 2)                                                                                                         \
    X(JUMP_IF_FALSE, 2)    /* pops the condition */                                                                    \
    X(JUMP_IF_FALSE_OR_POP, 2) /* for `and`: keeps the value if jumping */                                           \
    X(JUMP_IF_TRUE_OR_POP, 2)  /* for `or` */                                                                          \
    X(LOOP, 2)                                                                                                         \
    X(CALL, 1)                                                                                                         \
    X(RETURN, 0)                                                                                                       \
    X(CLOSURE, -1)                                                                                                     \
    X(LIST, 2)                                                                                                         \
    X(MAP, 2)                                                                                                          \
    X(INDEX_GET, 0)                                                                                                    \
    X(INDEX_SET, 0)                                                                                                    \
    X(FOR_ITER, 3)  /* slot of hidden (sequence, index) pair, jump offset when done */                                 \
    /* superinstructions, emitted only when optimisations are on */                                                    \
    X(ADD_CONST, 2)                                                                                                    \
    X(SUB_CONST, 2)                                                                                                    \
    X(JUMP_IF_NOT_LT, 2)                                                                                               \
    X(JUMP_IF_NOT_LE, 2)                                                                                               \
    X(JUMP_IF_NOT_GT, 2)                                                                                               \
    X(JUMP_IF_NOT_GE, 2)                                                                                               \
    X(JUMP_IF_NOT_EQ, 2)                                                                                               \
    X(JUMP_IF_NOT_NE, 2)                                                                                               \
    X(GET_LOCAL2, 2)                                                                                                   \
    X(FOR_RANGE, 3) /* slot of hidden (counter, limit), jump offset when done */

typedef enum {
#define X(name, n) OP_##name,
    OPCODES(X)
#undef X
        OP_COUNT
} OpCode;

extern const char *const OP_NAMES[];
extern const int OP_OPERANDS[];

// ---------------------------------------------------------------------------- VM

#define FRAMES_MAX 256
#define STACK_MAX (FRAMES_MAX * 256)

typedef struct {
    ObjClosure *closure;
    uint8_t *ip;
    Value *slots;
} CallFrame;

typedef struct {
    bool fold_constants;      // evaluate operations on literals at compile time
    bool superinstructions;   // fused compare-and-branch, x + constant, two-local loads, numeric for
    bool gc_stress;           // collect before every allocation (for testing the collector)
    bool disassemble;         // print the bytecode before running
} Options;

struct VM {
    CallFrame frames[FRAMES_MAX];
    int frame_count;
    Value *stack;
    Value *sp;
    ObjUpvalue *open_upvalues;

    // globals are resolved to slots at compile time; names are kept for error messages
    ValueArray globals;
    Table global_names; // name -> slot index
    Table strings;      // intern table: every string with the same contents is one object

    Obj *objects;
    size_t bytes_allocated;
    size_t next_gc;
    int gray_count, gray_capacity;
    Obj **gray;
    size_t collections;

    struct Compiler *compiler; // the compiler running, if any (its functions are GC roots)
    Options opts;
    FILE *out;
};

typedef enum { RESULT_OK, RESULT_COMPILE_ERROR, RESULT_RUNTIME_ERROR } Result;

// object.c
void *reallocate(VM *vm, void *ptr, size_t old_size, size_t new_size);
#define ALLOCATE(vm, type, n) ((type *)reallocate(vm, NULL, 0, sizeof(type) * (n)))
#define FREE_ARRAY(vm, type, ptr, n) reallocate(vm, ptr, sizeof(type) * (n), 0)
#define GROW_CAPACITY(c) ((c) < 8 ? 8 : (c) * 2)
void value_array_push(VM *vm, ValueArray *a, Value v);
void value_array_free(VM *vm, ValueArray *a);
void chunk_write(VM *vm, Chunk *c, uint8_t byte, int line);
int chunk_add_constant(VM *vm, Chunk *c, Value v);
ObjString *copy_string(VM *vm, const char *chars, int length);
ObjString *take_string(VM *vm, char *chars, int length); // takes ownership of a malloc'd buffer
ObjList *new_list(VM *vm);
ObjMap *new_map(VM *vm);
ObjFunction *new_function(VM *vm);
ObjClosure *new_closure(VM *vm, ObjFunction *f);
ObjUpvalue *new_upvalue(VM *vm, Value *slot);
ObjNative *new_native(VM *vm, NativeFn fn, int arity, const char *name);
void free_objects(VM *vm);
bool values_equal(Value a, Value b);
uint32_t hash_value(Value v);
void table_init(Table *t);
void table_free(VM *vm, Table *t);
bool table_get(Table *t, Value key, Value *out);
bool table_set(VM *vm, Table *t, Value key, Value value); // true if the key is new
bool table_delete(Table *t, Value key);
ObjString *table_find_string(Table *t, const char *chars, int length, uint32_t hash);
void print_value(FILE *f, Value v);
const char *type_name(Value v);
ObjString *value_to_string(VM *vm, Value v);

// gc (vm.c)
void collect_garbage(VM *vm);
void mark_value(VM *vm, Value v);
void mark_object(VM *vm, Obj *o);
void push(VM *vm, Value v);
Value pop(VM *vm);

// compiler.c
ObjFunction *compile(VM *vm, const char *source);
void mark_compiler_roots(VM *vm);

// vm.c
void vm_init(VM *vm, Options opts);
void vm_free(VM *vm);
Result interpret(VM *vm, const char *source);
int global_slot(VM *vm, ObjString *name); // find or create

// debug.c
void disassemble_chunk(FILE *f, Chunk *c, const char *name);
int disassemble_instruction(FILE *f, Chunk *c, int offset);

#endif
