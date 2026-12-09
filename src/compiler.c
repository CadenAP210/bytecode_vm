// Lexer and single-pass compiler: source text straight to bytecode, with no syntax tree.
//
// Expressions are parsed by precedence climbing (a Pratt parser). Variables are resolved while
// compiling: locals to stack slots, captured variables to upvalues, everything else to a global
// slot number. Optional peephole optimisations fold constant expressions and emit fused
// superinstructions.

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "kestrel.h"

// ---------------------------------------------------------------------------- lexer

typedef enum {
    T_LPAREN, T_RPAREN, T_LBRACKET, T_RBRACKET, T_LBRACE, T_RBRACE, T_COMMA, T_DOT, T_DOTDOT, T_COLON, T_SEMI,
    T_MINUS, T_PLUS, T_SLASH, T_STAR, T_PERCENT, T_BANG, T_BANG_EQ, T_EQ, T_EQ_EQ, T_GT, T_GE, T_LT, T_LE,
    T_PLUS_EQ, T_MINUS_EQ, T_STAR_EQ, T_SLASH_EQ,
    T_IDENT, T_STRING, T_NUMBER,
    T_AND, T_OR, T_LET, T_FN, T_RETURN, T_IF, T_ELSE, T_WHILE, T_FOR, T_IN, T_BREAK, T_CONTINUE, T_TRUE, T_FALSE,
    T_NIL,
    T_ERROR, T_EOF
} TokenType;

typedef struct {
    TokenType type;
    const char *start;
    int length;
    int line;
} Token;

typedef struct {
    const char *start, *cur;
    int line;
    int nesting;         // depth inside ( and [, where newlines do not end statements
    TokenType last;      // previous token, to decide whether a newline ends a statement
} Lexer;

static bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }

static Token make(Lexer *L, TokenType t) {
    Token tok = {t, L->start, (int)(L->cur - L->start), L->line};
    L->last = t;
    return tok;
}

static Token error_token(Lexer *L, const char *msg) {
    return (Token){T_ERROR, msg, (int)strlen(msg), L->line};
}

// A newline ends a statement if the line could end there (like Go's semicolon rule).
static bool ends_statement(TokenType t) {
    switch (t) {
    case T_IDENT: case T_NUMBER: case T_STRING: case T_RPAREN: case T_RBRACKET: case T_RBRACE: case T_RETURN:
    case T_BREAK: case T_CONTINUE: case T_TRUE: case T_FALSE: case T_NIL:
        return true;
    default:
        return false;
    }
}

static TokenType keyword(const char *s, int n) {
    static const struct { const char *w; TokenType t; } kw[] = {
        {"and", T_AND}, {"or", T_OR}, {"let", T_LET}, {"fn", T_FN}, {"return", T_RETURN}, {"if", T_IF},
        {"else", T_ELSE}, {"while", T_WHILE}, {"for", T_FOR}, {"in", T_IN}, {"break", T_BREAK},
        {"continue", T_CONTINUE}, {"true", T_TRUE}, {"false", T_FALSE}, {"nil", T_NIL},
    };
    for (size_t i = 0; i < sizeof kw / sizeof kw[0]; i++)
        if ((int)strlen(kw[i].w) == n && memcmp(kw[i].w, s, n) == 0) return kw[i].t;
    return T_IDENT;
}

static Token next_token(Lexer *L) {
    for (;;) {
        char c = *L->cur;
        if (c == ' ' || c == '\t' || c == '\r') {
            L->cur++;
        } else if (c == '\n') {
            if (L->nesting == 0 && ends_statement(L->last)) {
                L->start = L->cur;
                Token t = make(L, T_SEMI);
                t.length = 1;
                t.start = "\\n";
                L->cur++;
                L->line++;
                return t;
            }
            L->cur++;
            L->line++;
        } else if (c == '#') {
            while (*L->cur && *L->cur != '\n') L->cur++;
        } else {
            break;
        }
    }
    L->start = L->cur;
    if (*L->cur == '\0') {
        if (ends_statement(L->last)) return make(L, T_SEMI); // a final statement without a newline
        return make(L, T_EOF);
    }
    char c = *L->cur++;
    if (is_alpha(c)) {
        while (is_alpha(*L->cur) || is_digit(*L->cur)) L->cur++;
        return make(L, keyword(L->start, (int)(L->cur - L->start)));
    }
    if (is_digit(c)) {
        while (is_digit(*L->cur)) L->cur++;
        if (*L->cur == '.' && is_digit(L->cur[1])) {
            L->cur++;
            while (is_digit(*L->cur)) L->cur++;
        }
        if ((*L->cur == 'e' || *L->cur == 'E') && (is_digit(L->cur[1]) || ((L->cur[1] == '-' || L->cur[1] == '+') && is_digit(L->cur[2])))) {
            L->cur += 2;
            while (is_digit(*L->cur)) L->cur++;
        }
        return make(L, T_NUMBER);
    }
    switch (c) {
    case '(': L->nesting++; return make(L, T_LPAREN);
    case ')': if (L->nesting) L->nesting--; return make(L, T_RPAREN);
    case '[': L->nesting++; return make(L, T_LBRACKET);
    case ']': if (L->nesting) L->nesting--; return make(L, T_RBRACKET);
    case '{': return make(L, T_LBRACE);
    case '}': return make(L, T_RBRACE);
    case ',': return make(L, T_COMMA);
    case ':': return make(L, T_COLON);
    case ';': return make(L, T_SEMI);
    case '%': return make(L, T_PERCENT);
    case '.': if (*L->cur == '.') { L->cur++; return make(L, T_DOTDOT); } return make(L, T_DOT);
    case '-': if (*L->cur == '=') { L->cur++; return make(L, T_MINUS_EQ); } return make(L, T_MINUS);
    case '+': if (*L->cur == '=') { L->cur++; return make(L, T_PLUS_EQ); } return make(L, T_PLUS);
    case '*': if (*L->cur == '=') { L->cur++; return make(L, T_STAR_EQ); } return make(L, T_STAR);
    case '/': if (*L->cur == '=') { L->cur++; return make(L, T_SLASH_EQ); } return make(L, T_SLASH);
    case '!': if (*L->cur == '=') { L->cur++; return make(L, T_BANG_EQ); } return make(L, T_BANG);
    case '=': if (*L->cur == '=') { L->cur++; return make(L, T_EQ_EQ); } return make(L, T_EQ);
    case '<': if (*L->cur == '=') { L->cur++; return make(L, T_LE); } return make(L, T_LT);
    case '>': if (*L->cur == '=') { L->cur++; return make(L, T_GE); } return make(L, T_GT);
    case '"': {
        while (*L->cur && *L->cur != '"') {
            if (*L->cur == '\n') L->line++;
            if (*L->cur == '\\' && L->cur[1]) L->cur++;
            L->cur++;
        }
        if (!*L->cur) return error_token(L, "unterminated string");
        L->cur++;
        return make(L, T_STRING);
    }
    }
    return error_token(L, "unexpected character");
}

// ---------------------------------------------------------------------------- compiler state

typedef struct {
    Token name;
    int depth; // -1 while its initialiser is being compiled
    bool captured;
} Local;

typedef struct {
    uint8_t index;
    bool is_local;
} Upvalue;

typedef struct Loop {
    struct Loop *enclosing;
    int start;            // where `continue` goes (backward)
    int scope_depth;      // locals deeper than this are popped by break/continue
    int breaks[256];
    int break_count;
} Loop;

typedef enum { FN_SCRIPT, FN_FUNCTION } FnKind;

typedef struct Compiler {
    struct Compiler *enclosing;
    ObjFunction *function;
    FnKind kind;
    Local locals[256];
    int local_count;
    Upvalue upvalues[256];
    int scope_depth;
    Loop *loop;
    int last_op;    // offset of the last instruction emitted (for peephole rewrites)
    int last_label; // highest offset any jump targets; code before it must not be merged
} Compiler;

typedef struct {
    Lexer lexer;
    Token cur, prev;
    bool had_error, panic;
    VM *vm;
    Compiler *c;
} Parser;

static Parser P;

static Chunk *chunk(void) { return &P.c->function->chunk; }

static void error_at(Token *t, const char *msg) {
    if (P.panic) return;
    P.panic = true;
    P.had_error = true;
    fprintf(stderr, "[line %d] Error", t->line);
    if (t->type == T_EOF) fprintf(stderr, " at end");
    else if (t->type == T_SEMI && t->start[0] == '\\') fprintf(stderr, " at end of line");
    else if (t->type != T_ERROR) fprintf(stderr, " at '%.*s'", t->length, t->start);
    fprintf(stderr, ": %s\n", msg);
}

static void error(const char *msg) { error_at(&P.prev, msg); }

static void advance(void) {
    P.prev = P.cur;
    for (;;) {
        P.cur = next_token(&P.lexer);
        if (P.cur.type != T_ERROR) break;
        error_at(&P.cur, P.cur.start);
    }
}

static bool check(TokenType t) { return P.cur.type == t; }

static bool match(TokenType t) {
    if (!check(t)) return false;
    advance();
    return true;
}

static void consume(TokenType t, const char *msg) {
    if (check(t)) advance();
    else error_at(&P.cur, msg);
}

static void skip_semis(void) {
    while (match(T_SEMI)) {}
}

// ---------------------------------------------------------------------------- emitting

static void emit_byte(uint8_t b) { chunk_write(P.vm, chunk(), b, P.prev.line); }

static void emit_op(OpCode op) {
    P.c->last_op = chunk()->count;
    emit_byte(op);
}

static void emit_u16(int x) {
    emit_byte((x >> 8) & 0xff);
    emit_byte(x & 0xff);
}

static int read_u16_at(int off) { return (chunk()->code[off] << 8) | chunk()->code[off + 1]; }

static int make_constant(Value v) {
    int k = chunk_add_constant(P.vm, chunk(), v);
    if (k > 0xffff) error("too many constants in one function");
    return k;
}

static void emit_constant(Value v) {
    // add the constant first: until it is in the table nothing keeps v alive, and emitting the
    // opcode can grow the code array and trigger a collection
    int k = make_constant(v);
    emit_op(OP_CONST);
    emit_u16(k);
}

static int emit_jump(OpCode op) {
    emit_op(op);
    emit_u16(0xffff);
    return chunk()->count - 2;
}

static void mark_label(void) {
    if (chunk()->count > P.c->last_label) P.c->last_label = chunk()->count;
}

static void patch_jump(int at) {
    int dist = chunk()->count - at - 2;
    if (dist > 0xffff) error("jump too long");
    chunk()->code[at] = (dist >> 8) & 0xff;
    chunk()->code[at + 1] = dist & 0xff;
    mark_label();
}

static void emit_loop(int start) {
    emit_op(OP_LOOP);
    int dist = chunk()->count - start + 2;
    if (dist > 0xffff) error("loop body too long");
    emit_u16(dist);
}

/// If [start, end of code) is exactly one CONST instruction, return its constant.
static bool single_constant(int start, Value *out) {
    if (chunk()->count - start != 3 || chunk()->code[start] != OP_CONST) return false;
    if (P.c->last_label > start) return false;
    *out = chunk()->constants.items[read_u16_at(start + 1)];
    return true;
}

static void truncate_to(int start) {
    chunk()->count = start;
    P.c->last_op = -1;
}

// ---------------------------------------------------------------------------- scopes and variables

static void init_compiler(Compiler *c, FnKind kind) {
    c->enclosing = P.c;
    c->function = NULL;
    c->kind = kind;
    c->local_count = 0;
    c->scope_depth = 0;
    c->loop = NULL;
    c->last_op = -1;
    c->last_label = 0;
    P.c = c;
    P.vm->compiler = c;
    c->function = new_function(P.vm);
    if (kind != FN_SCRIPT && P.prev.type == T_IDENT) c->function->name = copy_string(P.vm, P.prev.start, P.prev.length);
    // slot 0 holds the function being called
    Local *l = &c->locals[c->local_count++];
    l->depth = 0;
    l->captured = false;
    l->name.start = "";
    l->name.length = 0;
}

static ObjFunction *end_compiler(void) {
    emit_op(OP_NIL);
    emit_op(OP_RETURN);
    ObjFunction *f = P.c->function;
    if (P.vm->opts.disassemble && !P.had_error) disassemble_chunk(stderr, &f->chunk, f->name ? f->name->chars : "<script>");
    P.c = P.c->enclosing;
    P.vm->compiler = P.c;
    return f;
}

static void begin_scope(void) { P.c->scope_depth++; }

static void pop_locals_above(int depth) {
    for (int i = P.c->local_count - 1; i >= 0 && P.c->locals[i].depth > depth; i--)
        emit_op(P.c->locals[i].captured ? OP_CLOSE_UPVALUE : OP_POP);
}

static void end_scope(void) {
    P.c->scope_depth--;
    pop_locals_above(P.c->scope_depth);
    while (P.c->local_count > 0 && P.c->locals[P.c->local_count - 1].depth > P.c->scope_depth) P.c->local_count--;
}

static bool same_name(Token *a, Token *b) { return a->length == b->length && memcmp(a->start, b->start, a->length) == 0; }

static int resolve_local(Compiler *c, Token *name) {
    for (int i = c->local_count - 1; i >= 0; i--) {
        if (same_name(name, &c->locals[i].name)) {
            if (c->locals[i].depth == -1) error("a variable cannot be used in its own initialiser");
            return i;
        }
    }
    return -1;
}

static int add_upvalue(Compiler *c, uint8_t index, bool is_local) {
    int n = c->function->upvalue_count;
    for (int i = 0; i < n; i++)
        if (c->upvalues[i].index == index && c->upvalues[i].is_local == is_local) return i;
    if (n == 256) {
        error("too many captured variables in one function");
        return 0;
    }
    c->upvalues[n] = (Upvalue){index, is_local};
    return c->function->upvalue_count++;
}

static int resolve_upvalue(Compiler *c, Token *name) {
    if (!c->enclosing) return -1;
    int local = resolve_local(c->enclosing, name);
    if (local != -1) {
        c->enclosing->locals[local].captured = true;
        return add_upvalue(c, (uint8_t)local, true);
    }
    int up = resolve_upvalue(c->enclosing, name);
    if (up != -1) return add_upvalue(c, (uint8_t)up, false);
    return -1;
}

static int global_for(Token *name) {
    ObjString *s = copy_string(P.vm, name->start, name->length);
    return global_slot(P.vm, s);
}

static void add_local(Token name) {
    if (P.c->local_count == 256) {
        error("too many local variables in one function");
        return;
    }
    Local *l = &P.c->locals[P.c->local_count++];
    l->name = name;
    l->depth = -1;
    l->captured = false;
}

static void declare_local(Token name) {
    for (int i = P.c->local_count - 1; i >= 0; i--) {
        Local *l = &P.c->locals[i];
        if (l->depth != -1 && l->depth < P.c->scope_depth) break;
        if (same_name(&name, &l->name)) error("a variable with this name already exists in this scope");
    }
    add_local(name);
}

static void mark_initialised(void) {
    if (P.c->scope_depth > 0) P.c->locals[P.c->local_count - 1].depth = P.c->scope_depth;
}

static Token synthetic(const char *name) {
    Token t = {T_IDENT, name, (int)strlen(name), P.prev.line};
    return t;
}

// ---------------------------------------------------------------------------- expressions

typedef enum {
    PREC_NONE, PREC_ASSIGN, PREC_OR, PREC_AND, PREC_EQUALITY, PREC_COMPARE, PREC_TERM, PREC_FACTOR, PREC_UNARY,
    PREC_CALL, PREC_PRIMARY
} Prec;

typedef void (*PrefixFn)(bool can_assign);
typedef void (*InfixFn)(bool can_assign, int lhs_start);

typedef struct {
    PrefixFn prefix;
    InfixFn infix;
    Prec prec;
} Rule;

static Rule *get_rule(TokenType t);
static void expression(void);
static void parse_prec(Prec p);
static void statement(void);
static void block(void);
static void function_body(FnKind kind);

static void number(bool can_assign) {
    (void)can_assign;
    emit_constant(NUM_VAL(strtod(P.prev.start, NULL)));
}

static void string(bool can_assign) {
    (void)can_assign;
    const char *s = P.prev.start + 1;
    int n = P.prev.length - 2;
    char *buf = malloc(n + 1);
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] == '\\' && i + 1 < n) {
            char e = s[++i];
            buf[k++] = e == 'n' ? '\n' : e == 't' ? '\t' : e == '0' ? '\0' : e; // \" \\ and others: the character itself
        } else {
            buf[k++] = s[i];
        }
    }
    emit_constant(OBJ_VAL(take_string(P.vm, buf, k)));
}

static void literal(bool can_assign) {
    (void)can_assign;
    switch (P.prev.type) {
    case T_TRUE: emit_op(OP_TRUE); break;
    case T_FALSE: emit_op(OP_FALSE); break;
    case T_NIL: emit_op(OP_NIL); break;
    default: break;
    }
}

static void grouping(bool can_assign) {
    (void)can_assign;
    expression();
    consume(T_RPAREN, "expected ')'");
}

static OpCode compound_op(TokenType t) {
    switch (t) {
    case T_PLUS_EQ: return OP_ADD;
    case T_MINUS_EQ: return OP_SUB;
    case T_STAR_EQ: return OP_MUL;
    default: return OP_DIV;
    }
}

static bool is_compound(TokenType t) { return t == T_PLUS_EQ || t == T_MINUS_EQ || t == T_STAR_EQ || t == T_SLASH_EQ; }

static void emit_get_local(int slot) {
    // two loads in a row become one instruction
    Chunk *ch = chunk();
    if (P.vm->opts.superinstructions && P.c->last_op >= 0 && P.c->last_op == ch->count - 2 &&
        ch->code[P.c->last_op] == OP_GET_LOCAL && P.c->last_label <= P.c->last_op) {
        int first = ch->code[P.c->last_op + 1];
        ch->code[P.c->last_op] = OP_GET_LOCAL2;
        ch->code[P.c->last_op + 1] = (uint8_t)first;
        emit_byte((uint8_t)slot);
        return;
    }
    emit_op(OP_GET_LOCAL);
    emit_byte((uint8_t)slot);
}

static void named_variable(Token name, bool can_assign) {
    OpCode get, set;
    int arg = resolve_local(P.c, &name);
    bool wide = false;
    if (arg != -1) {
        get = OP_GET_LOCAL;
        set = OP_SET_LOCAL;
    } else if ((arg = resolve_upvalue(P.c, &name)) != -1) {
        get = OP_GET_UPVALUE;
        set = OP_SET_UPVALUE;
    } else {
        arg = global_for(&name);
        get = OP_GET_GLOBAL;
        set = OP_SET_GLOBAL;
        wide = true;
    }
    #define EMIT_ARG(op)                                                                                               \
        do {                                                                                                           \
            emit_op(op);                                                                                               \
            if (wide) emit_u16(arg);                                                                                   \
            else emit_byte((uint8_t)arg);                                                                              \
        } while (0)
    if (can_assign && match(T_EQ)) {
        expression();
        EMIT_ARG(set);
    } else if (can_assign && is_compound(P.cur.type)) {
        OpCode op = compound_op(P.cur.type);
        advance();
        if (get == OP_GET_LOCAL) emit_get_local(arg);
        else EMIT_ARG(get);
        expression();
        emit_op(op);
        EMIT_ARG(set);
    } else if (get == OP_GET_LOCAL) {
        emit_get_local(arg);
    } else {
        EMIT_ARG(get);
    }
    #undef EMIT_ARG
}

static void variable(bool can_assign) { named_variable(P.prev, can_assign); }

static Value fold_unary(OpCode op, Value v, bool *ok) {
    *ok = true;
    if (op == OP_NEG && IS_NUM(v)) return NUM_VAL(-AS_NUM(v));
    *ok = false;
    return NIL_VAL;
}

static void unary(bool can_assign) {
    (void)can_assign;
    TokenType op = P.prev.type;
    int start = chunk()->count;
    parse_prec(PREC_UNARY);
    if (op == T_MINUS) {
        Value v;
        bool ok;
        if (P.vm->opts.fold_constants && single_constant(start, &v)) {
            Value r = fold_unary(OP_NEG, v, &ok);
            if (ok) {
                truncate_to(start);
                emit_constant(r);
                return;
            }
        }
        emit_op(OP_NEG);
    } else {
        emit_op(OP_NOT);
    }
}

/// Evaluate a binary operation on two constants at compile time, if it cannot fail.
static bool fold_binary(OpCode op, Value a, Value b, Value *out) {
    if (IS_NUM(a) && IS_NUM(b)) {
        double x = AS_NUM(a), y = AS_NUM(b);
        switch (op) {
        case OP_ADD: *out = NUM_VAL(x + y); return true;
        case OP_SUB: *out = NUM_VAL(x - y); return true;
        case OP_MUL: *out = NUM_VAL(x * y); return true;
        case OP_DIV: if (y == 0) return false; *out = NUM_VAL(x / y); return true;
        case OP_MOD: {
            if (y == 0) return false;
            double m = fmod(x, y);
            if (m != 0 && ((m < 0) != (y < 0))) m += y; // same rule as the VM: the sign of the divisor
            *out = NUM_VAL(m);
            return true;
        }
        case OP_LT: *out = BOOL_VAL(x < y); return true;
        case OP_LE: *out = BOOL_VAL(x <= y); return true;
        case OP_GT: *out = BOOL_VAL(x > y); return true;
        case OP_GE: *out = BOOL_VAL(x >= y); return true;
        default: break;
        }
    }
    if (op == OP_EQ) { *out = BOOL_VAL(values_equal(a, b)); return true; }
    if (op == OP_NE) { *out = BOOL_VAL(!values_equal(a, b)); return true; }
    if (op == OP_ADD && IS_STRING(a) && IS_STRING(b)) {
        int n = AS_STRING(a)->length + AS_STRING(b)->length;
        char *buf = malloc(n + 1);
        memcpy(buf, AS_STRING(a)->chars, AS_STRING(a)->length);
        memcpy(buf + AS_STRING(a)->length, AS_STRING(b)->chars, AS_STRING(b)->length);
        *out = OBJ_VAL(take_string(P.vm, buf, n));
        return true;
    }
    return false;
}

static void binary(bool can_assign, int lhs_start) {
    (void)can_assign;
    TokenType t = P.prev.type;
    Rule *r = get_rule(t);
    int rhs_start = chunk()->count;
    parse_prec((Prec)(r->prec + 1));
    OpCode op;
    switch (t) {
    case T_PLUS: op = OP_ADD; break;
    case T_MINUS: op = OP_SUB; break;
    case T_STAR: op = OP_MUL; break;
    case T_SLASH: op = OP_DIV; break;
    case T_PERCENT: op = OP_MOD; break;
    case T_EQ_EQ: op = OP_EQ; break;
    case T_BANG_EQ: op = OP_NE; break;
    case T_LT: op = OP_LT; break;
    case T_LE: op = OP_LE; break;
    case T_GT: op = OP_GT; break;
    default: op = OP_GE; break;
    }
    Value b;
    bool rhs_const = single_constant(rhs_start, &b);
    if (P.vm->opts.fold_constants && rhs_const) {
        // is the left side a lone constant too?
        int save = chunk()->count;
        chunk()->count = rhs_start;
        Value a, folded;
        bool lhs_const = single_constant(lhs_start, &a);
        chunk()->count = save;
        if (lhs_const && fold_binary(op, a, b, &folded)) {
            truncate_to(lhs_start);
            emit_constant(folded);
            return;
        }
    }
    if (P.vm->opts.superinstructions && rhs_const && IS_NUM(b) && (op == OP_ADD || op == OP_SUB)) {
        int k = read_u16_at(rhs_start + 1);
        truncate_to(rhs_start);
        emit_op(op == OP_ADD ? OP_ADD_CONST : OP_SUB_CONST);
        emit_u16(k);
        return;
    }
    emit_op(op);
}

static void and_(bool can_assign, int lhs_start) {
    (void)can_assign;
    (void)lhs_start;
    int j = emit_jump(OP_JUMP_IF_FALSE_OR_POP);
    parse_prec(PREC_AND);
    patch_jump(j);
}

static void or_(bool can_assign, int lhs_start) {
    (void)can_assign;
    (void)lhs_start;
    int j = emit_jump(OP_JUMP_IF_TRUE_OR_POP);
    parse_prec(PREC_OR);
    patch_jump(j);
}

static int argument_list(TokenType close) {
    int n = 0;
    if (!check(close)) {
        do {
            skip_semis();
            if (check(close)) break; // trailing comma
            expression();
            if (n == 255) error("too many arguments");
            n++;
            skip_semis();
        } while (match(T_COMMA));
    }
    consume(close, close == T_RPAREN ? "expected ')' after arguments" : "expected ']'");
    return n;
}

static void call(bool can_assign, int lhs_start) {
    (void)can_assign;
    (void)lhs_start;
    int n = argument_list(T_RPAREN);
    emit_op(OP_CALL);
    emit_byte((uint8_t)n);
}

static void finish_index(bool can_assign) {
    if (can_assign && match(T_EQ)) {
        expression();
        emit_op(OP_INDEX_SET);
    } else if (can_assign && is_compound(P.cur.type)) {
        // a[k] op= v  ->  a k a k INDEX_GET v op INDEX_SET
        OpCode op = compound_op(P.cur.type);
        advance();
        emit_op(OP_DUP2);
        emit_op(OP_INDEX_GET);
        expression();
        emit_op(op);
        emit_op(OP_INDEX_SET);
    } else {
        emit_op(OP_INDEX_GET);
    }
}

static void index_(bool can_assign, int lhs_start) {
    (void)lhs_start;
    expression();
    consume(T_RBRACKET, "expected ']' after index");
    finish_index(can_assign);
}

static void dot(bool can_assign, int lhs_start) {
    (void)lhs_start;
    consume(T_IDENT, "expected a field name after '.'");
    emit_constant(OBJ_VAL(copy_string(P.vm, P.prev.start, P.prev.length))); // m.key means m["key"]
    finish_index(can_assign);
}

static void list(bool can_assign) {
    (void)can_assign;
    int n = 0;
    if (!check(T_RBRACKET)) {
        do {
            if (check(T_RBRACKET)) break;
            expression();
            n++;
        } while (match(T_COMMA));
    }
    consume(T_RBRACKET, "expected ']' after list items");
    if (n > 0xffff) error("list literal too long");
    emit_op(OP_LIST);
    emit_u16(n);
}

static void map(bool can_assign) {
    (void)can_assign;
    int n = 0;
    skip_semis();
    if (!check(T_RBRACE)) {
        do {
            skip_semis();
            if (check(T_RBRACE)) break;
            if (match(T_IDENT)) {
                emit_constant(OBJ_VAL(copy_string(P.vm, P.prev.start, P.prev.length))); // {key: v} means {"key": v}
            } else {
                expression();
            }
            consume(T_COLON, "expected ':' after map key");
            expression();
            n++;
            skip_semis();
        } while (match(T_COMMA));
    }
    skip_semis();
    consume(T_RBRACE, "expected '}' after map items");
    emit_op(OP_MAP);
    emit_u16(n);
}

static void lambda(bool can_assign) {
    (void)can_assign;
    function_body(FN_FUNCTION);
}

static Rule rules[] = {
    [T_LPAREN] = {grouping, call, PREC_CALL},
    [T_LBRACKET] = {list, index_, PREC_CALL},
    [T_LBRACE] = {map, NULL, PREC_NONE},
    [T_DOT] = {NULL, dot, PREC_CALL},
    [T_MINUS] = {unary, binary, PREC_TERM},
    [T_PLUS] = {NULL, binary, PREC_TERM},
    [T_SLASH] = {NULL, binary, PREC_FACTOR},
    [T_STAR] = {NULL, binary, PREC_FACTOR},
    [T_PERCENT] = {NULL, binary, PREC_FACTOR},
    [T_BANG] = {unary, NULL, PREC_NONE},
    [T_BANG_EQ] = {NULL, binary, PREC_EQUALITY},
    [T_EQ_EQ] = {NULL, binary, PREC_EQUALITY},
    [T_GT] = {NULL, binary, PREC_COMPARE},
    [T_GE] = {NULL, binary, PREC_COMPARE},
    [T_LT] = {NULL, binary, PREC_COMPARE},
    [T_LE] = {NULL, binary, PREC_COMPARE},
    [T_IDENT] = {variable, NULL, PREC_NONE},
    [T_STRING] = {string, NULL, PREC_NONE},
    [T_NUMBER] = {number, NULL, PREC_NONE},
    [T_AND] = {NULL, and_, PREC_AND},
    [T_OR] = {NULL, or_, PREC_OR},
    [T_TRUE] = {literal, NULL, PREC_NONE},
    [T_FALSE] = {literal, NULL, PREC_NONE},
    [T_NIL] = {literal, NULL, PREC_NONE},
    [T_FN] = {lambda, NULL, PREC_NONE},
    [T_EOF] = {NULL, NULL, PREC_NONE},
};

static Rule *get_rule(TokenType t) {
    static Rule none = {NULL, NULL, PREC_NONE};
    if ((size_t)t < sizeof rules / sizeof rules[0]) return &rules[t];
    return &none;
}

static void parse_prec(Prec p) {
    int start = chunk()->count;
    advance();
    PrefixFn prefix = get_rule(P.prev.type)->prefix;
    if (!prefix) {
        error("expected an expression");
        return;
    }
    bool can_assign = p <= PREC_ASSIGN;
    prefix(can_assign);
    while (p <= get_rule(P.cur.type)->prec) {
        advance();
        get_rule(P.prev.type)->infix(can_assign, start);
    }
    if (can_assign && (check(T_EQ) || is_compound(P.cur.type))) error("invalid assignment target");
}

static void expression(void) { parse_prec(PREC_ASSIGN); }

// ---------------------------------------------------------------------------- statements

/// Emit a conditional jump on the value of the condition just compiled, fusing a preceding
/// comparison into the jump when superinstructions are on.
static int emit_condition_jump(void) {
    Chunk *ch = chunk();
    int at = P.c->last_op;
    if (P.vm->opts.superinstructions && at >= 0 && at == ch->count - 1 && P.c->last_label <= at) {
        OpCode fused = OP_COUNT;
        switch (ch->code[at]) {
        case OP_LT: fused = OP_JUMP_IF_NOT_LT; break;
        case OP_LE: fused = OP_JUMP_IF_NOT_LE; break;
        case OP_GT: fused = OP_JUMP_IF_NOT_GT; break;
        case OP_GE: fused = OP_JUMP_IF_NOT_GE; break;
        case OP_EQ: fused = OP_JUMP_IF_NOT_EQ; break;
        case OP_NE: fused = OP_JUMP_IF_NOT_NE; break;
        default: break;
        }
        if (fused != OP_COUNT) {
            truncate_to(at);
            return emit_jump(fused);
        }
    }
    return emit_jump(OP_JUMP_IF_FALSE);
}

static void function_body(FnKind kind) {
    Compiler c;
    init_compiler(&c, kind);
    begin_scope();
    consume(T_LPAREN, "expected '(' after function name");
    if (!check(T_RPAREN)) {
        do {
            if (++c.function->arity > 255) error("too many parameters");
            consume(T_IDENT, "expected a parameter name");
            declare_local(P.prev);
            mark_initialised();
        } while (match(T_COMMA));
    }
    consume(T_RPAREN, "expected ')' after parameters");
    consume(T_LBRACE, "expected '{' before function body");
    block();
    ObjFunction *f = end_compiler();
    int k = make_constant(OBJ_VAL(f)); // before emitting anything (see emit_constant)
    emit_op(OP_CLOSURE);
    emit_u16(k);
    for (int i = 0; i < f->upvalue_count; i++) {
        emit_byte(c.upvalues[i].is_local ? 1 : 0);
        emit_byte(c.upvalues[i].index);
    }
}

static void fn_declaration(void) {
    consume(T_IDENT, "expected a function name");
    Token name = P.prev;
    if (P.c->scope_depth > 0) {
        declare_local(name);
        mark_initialised(); // lets the function call itself
        function_body(FN_FUNCTION);
    } else {
        int g = global_for(&name);
        function_body(FN_FUNCTION);
        emit_op(OP_DEF_GLOBAL);
        emit_u16(g);
    }
}

static void let_declaration(void) {
    consume(T_IDENT, "expected a variable name");
    Token name = P.prev;
    if (P.c->scope_depth > 0) {
        declare_local(name);
        if (match(T_EQ)) expression();
        else emit_op(OP_NIL);
        mark_initialised();
    } else {
        int g = global_for(&name);
        if (match(T_EQ)) expression();
        else emit_op(OP_NIL);
        emit_op(OP_DEF_GLOBAL);
        emit_u16(g);
    }
}

static void block(void) {
    skip_semis();
    while (!check(T_RBRACE) && !check(T_EOF)) {
        statement();
        skip_semis();
    }
    consume(T_RBRACE, "expected '}' after block");
}

static void scoped_block(void) {
    begin_scope();
    consume(T_LBRACE, "expected '{'");
    block();
    end_scope();
}

static void if_statement(void) {
    expression();
    int else_jump = emit_condition_jump();
    scoped_block();
    if (match(T_ELSE)) {
        int end_jump = emit_jump(OP_JUMP);
        patch_jump(else_jump);
        if (match(T_IF)) if_statement();
        else scoped_block();
        patch_jump(end_jump);
    } else {
        patch_jump(else_jump);
    }
}

static void begin_loop(Loop *loop, int start) {
    loop->enclosing = P.c->loop;
    loop->start = start;
    loop->scope_depth = P.c->scope_depth;
    loop->break_count = 0;
    P.c->loop = loop;
}

static void end_loop(Loop *loop) {
    for (int i = 0; i < loop->break_count; i++) patch_jump(loop->breaks[i]);
    P.c->loop = loop->enclosing;
}

static void while_statement(void) {
    int start = chunk()->count;
    mark_label();
    expression();
    int exit = emit_condition_jump();
    Loop loop;
    begin_loop(&loop, start);
    scoped_block();
    emit_loop(start);
    patch_jump(exit);
    end_loop(&loop);
}

/// for x in sequence { }   or   for i in a..b { }
static void for_statement(void) {
    consume(T_IDENT, "expected a loop variable");
    Token var = P.prev;
    consume(T_IN, "expected 'in'");
    begin_scope();
    expression();
    bool range = match(T_DOTDOT);
    if (range) expression();
    else emit_constant(NUM_VAL(0));
    // hidden locals: (sequence, index) or (counter, limit)
    int slot = P.c->local_count;
    add_local(synthetic(range ? "(counter)" : "(sequence)"));
    mark_initialised();
    add_local(synthetic(range ? "(limit)" : "(index)"));
    mark_initialised();
    int start = chunk()->count;
    mark_label();
    int exit;
    if (!range) {
        emit_op(OP_FOR_ITER);
        emit_byte((uint8_t)slot);
        emit_u16(0xffff);
        exit = chunk()->count - 2;
    } else if (P.vm->opts.superinstructions) {
        emit_op(OP_FOR_RANGE);
        emit_byte((uint8_t)slot);
        emit_u16(0xffff);
        exit = chunk()->count - 2;
    } else {
        // while counter < limit: push counter as the loop variable, then counter = counter + 1
        emit_op(OP_GET_LOCAL);
        emit_byte((uint8_t)slot);
        emit_op(OP_GET_LOCAL);
        emit_byte((uint8_t)(slot + 1));
        emit_op(OP_LT);
        exit = emit_jump(OP_JUMP_IF_FALSE);
        emit_op(OP_GET_LOCAL);
        emit_byte((uint8_t)slot);
        emit_op(OP_GET_LOCAL);
        emit_byte((uint8_t)slot);
        emit_constant(NUM_VAL(1));
        emit_op(OP_ADD);
        emit_op(OP_SET_LOCAL);
        emit_byte((uint8_t)slot);
        emit_op(OP_POP);
    }
    Loop loop;
    begin_loop(&loop, start);
    // the loop variable is a fresh local each iteration, so closures capture each value separately
    begin_scope();
    add_local(var);
    mark_initialised();
    consume(T_LBRACE, "expected '{' after for clause");
    block();
    end_scope();
    emit_loop(start);
    patch_jump(exit);
    end_loop(&loop);
    end_scope();
}

static void return_statement(void) {
    if (P.c->kind == FN_SCRIPT) error("cannot return from top-level code");
    if (check(T_SEMI) || check(T_RBRACE)) emit_op(OP_NIL);
    else expression();
    emit_op(OP_RETURN);
}

static void break_continue(bool is_break) {
    Loop *loop = P.c->loop;
    if (!loop) {
        error(is_break ? "'break' outside a loop" : "'continue' outside a loop");
        return;
    }
    pop_locals_above(loop->scope_depth);
    if (is_break) {
        if (loop->break_count == 256) error("too many breaks in one loop");
        else loop->breaks[loop->break_count++] = emit_jump(OP_JUMP);
    } else {
        emit_loop(loop->start);
    }
}

static void synchronize(void) {
    P.panic = false;
    while (!check(T_EOF)) {
        if (P.prev.type == T_SEMI) return;
        switch (P.cur.type) {
        case T_LET: case T_FN: case T_IF: case T_WHILE: case T_FOR: case T_RETURN:
            return;
        default:
            advance();
        }
    }
}

static void statement(void) {
    if (match(T_LET)) let_declaration();
    else if (check(T_FN)) {
        // `fn name(...)` declares a function; `fn(...)` starts an expression
        advance();
        if (check(T_IDENT)) {
            fn_declaration();
        } else {
            int start = chunk()->count;
            lambda(false);
            while (PREC_ASSIGN <= get_rule(P.cur.type)->prec) {
                advance();
                get_rule(P.prev.type)->infix(false, start);
            }
            emit_op(OP_POP);
        }
    } else if (match(T_IF)) if_statement();
    else if (match(T_WHILE)) while_statement();
    else if (match(T_FOR)) for_statement();
    else if (match(T_RETURN)) return_statement();
    else if (match(T_BREAK)) break_continue(true);
    else if (match(T_CONTINUE)) break_continue(false);
    else if (check(T_LBRACE)) scoped_block();
    else {
        expression();
        emit_op(OP_POP);
    }
    // statements end at a new line or ';', or right after a closing brace
    if (P.prev.type != T_RBRACE && !check(T_RBRACE) && !check(T_EOF)) consume(T_SEMI, "expected a new line or ';' after statement");
    if (P.panic) synchronize();
}

ObjFunction *compile(VM *vm, const char *source) {
    P.lexer = (Lexer){source, source, 1, 0, T_SEMI};
    P.had_error = P.panic = false;
    P.vm = vm;
    P.c = NULL;
    Compiler c;
    init_compiler(&c, FN_SCRIPT);
    advance();
    skip_semis();
    while (!match(T_EOF)) {
        statement();
        skip_semis();
    }
    ObjFunction *f = end_compiler();
    return P.had_error ? NULL : f;
}

void mark_compiler_roots(VM *vm) {
    for (Compiler *c = vm->compiler; c; c = c->enclosing) mark_object(vm, (Obj *)c->function);
}
