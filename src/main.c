// kestrel [options] file.ks     run a program
// kestrel [options] -e 'code'   run code from the command line
// kestrel                       read-eval-print loop
//
// options: --no-opt (no constant folding or superinstructions), --disassemble, --gc-stress, --stats

#include <stdlib.h>
#include <string.h>

#include "kestrel.h"

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        exit(74);
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *buf = malloc(n + 1);
    if (fread(buf, 1, n, f) != (size_t)n) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(74);
    }
    buf[n] = '\0';
    fclose(f);
    return buf;
}

int main(int argc, char **argv) {
    Options opts = {.fold_constants = true, .superinstructions = true};
    const char *path = NULL, *code = NULL;
    bool stats = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--no-opt")) opts.fold_constants = opts.superinstructions = false;
        else if (!strcmp(argv[i], "--no-fold")) opts.fold_constants = false;
        else if (!strcmp(argv[i], "--no-super")) opts.superinstructions = false;
        else if (!strcmp(argv[i], "--disassemble")) opts.disassemble = true;
        else if (!strcmp(argv[i], "--gc-stress")) opts.gc_stress = true;
        else if (!strcmp(argv[i], "--stats")) stats = true;
        else if (!strcmp(argv[i], "-e") && i + 1 < argc) code = argv[++i];
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            puts("usage: kestrel [--no-opt|--no-fold|--no-super] [--disassemble] [--gc-stress] [--stats] [file.ks | -e code]");
            return 0;
        } else path = argv[i];
    }
    VM vm;
    vm_init(&vm, opts);
    int status = 0;
    if (path || code) {
        char *src = code ? strdup(code) : read_file(path);
        Result r = interpret(&vm, src);
        free(src);
        status = r == RESULT_COMPILE_ERROR ? 65 : r == RESULT_RUNTIME_ERROR ? 70 : 0;
    } else {
        char line[4096];
        for (;;) {
            printf("> ");
            fflush(stdout);
            if (!fgets(line, sizeof line, stdin)) break;
            interpret(&vm, line);
        }
    }
    if (stats) fprintf(stderr, "[%zu collections, %zu bytes live]\n", vm.collections, vm.bytes_allocated);
    fflush(stdout);
    vm_free(&vm);
    return status;
}
