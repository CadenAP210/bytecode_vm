// Disassembler: prints bytecode in a readable form (kestrel --disassemble).

#include "kestrel.h"

const char *const OP_NAMES[] = {
#define X(name, n) #name,
    OPCODES(X)
#undef X
};

const int OP_OPERANDS[] = {
#define X(name, n) n,
    OPCODES(X)
#undef X
};

void disassemble_chunk(FILE *f, Chunk *c, const char *name) {
    fprintf(f, "== %s ==\n", name);
    for (int off = 0; off < c->count;) off = disassemble_instruction(f, c, off);
}

int disassemble_instruction(FILE *f, Chunk *c, int off) {
    uint8_t op = c->code[off];
    fprintf(f, "%04d %4d  %-22s", off, c->lines[off], op < OP_COUNT ? OP_NAMES[op] : "???");
    uint16_t u16 = off + 2 < c->count ? (uint16_t)((c->code[off + 1] << 8) | c->code[off + 2]) : 0;
    switch (op) {
    case OP_CONST:
    case OP_ADD_CONST:
    case OP_SUB_CONST:
        fprintf(f, "%5d  ", u16);
        print_value(f, c->constants.items[u16]);
        fputc('\n', f);
        return off + 3;
    case OP_JUMP:
    case OP_JUMP_IF_FALSE:
    case OP_JUMP_IF_FALSE_OR_POP:
    case OP_JUMP_IF_TRUE_OR_POP:
    case OP_JUMP_IF_NOT_LT:
    case OP_JUMP_IF_NOT_LE:
    case OP_JUMP_IF_NOT_GT:
    case OP_JUMP_IF_NOT_GE:
    case OP_JUMP_IF_NOT_EQ:
    case OP_JUMP_IF_NOT_NE:
        fprintf(f, "-> %d\n", off + 3 + u16);
        return off + 3;
    case OP_LOOP:
        fprintf(f, "-> %d\n", off + 3 - u16);
        return off + 3;
    case OP_FOR_ITER:
    case OP_FOR_RANGE: {
        uint16_t j = (uint16_t)((c->code[off + 2] << 8) | c->code[off + 3]);
        fprintf(f, "slot %d, done -> %d\n", c->code[off + 1], off + 4 + j);
        return off + 4;
    }
    case OP_CLOSURE: {
        ObjFunction *fn = AS_FUNCTION(c->constants.items[u16]);
        fprintf(f, "%5d  ", u16);
        print_value(f, OBJ_VAL(fn));
        fputc('\n', f);
        off += 3;
        for (int i = 0; i < fn->upvalue_count; i++) {
            fprintf(f, "%04d      |   captures %s %d\n", off, c->code[off] ? "local" : "upvalue", c->code[off + 1]);
            off += 2;
        }
        return off;
    }
    default:
        if (OP_OPERANDS[op] == 1) fprintf(f, "%5d\n", c->code[off + 1]);
        else if (OP_OPERANDS[op] == 2 && op == OP_GET_LOCAL2) fprintf(f, "%5d %d\n", c->code[off + 1], c->code[off + 2]);
        else if (OP_OPERANDS[op] == 2) fprintf(f, "%5d\n", u16);
        else fputc('\n', f);
        return off + 1 + (OP_OPERANDS[op] > 0 ? OP_OPERANDS[op] : 0);
    }
}
