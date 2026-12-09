# Kestrel: a bytecode compiler and VM

Kestrel is a small dynamically typed language with closures, lists and maps. It's implemented
from scratch in about 3,000 lines of C with no dependencies. A single-pass compiler turns source
straight into bytecode for a stack-based virtual machine, and a mark-and-sweep garbage collector
manages memory. On the benchmarks below it runs as fast as CPython 3.14 or faster, and up to
2.5× faster on loops.

```
fn make_counter() {
  let n = 0
  return fn(step) { n += step; return n }
}
let c = make_counter()
c(1); c(1)
print(c(5))                          # 7

let people = [{name: "Ada", born: 1815}, {name: "Alan", born: 1912}]
for p in people {
  if p.born > 1900 { print(p.name + " was born in the 20th century") }
}
for i in 0..3 { print(i * i) }       # 0 1 4
```

## Build and run

```bash
make                         # build/kestrel (and build/kestrel-switch, for comparison)
./build/kestrel examples/life.ks
./build/kestrel -e 'print(1 + 2)'
./build/kestrel              # interactive prompt
./build/kestrel --disassemble bench/fib.ks   # show the bytecode
make test                    # the test suite, four ways (see below)
python3 bench/run.py         # the benchmarks
```

## The language

- **Values:** `nil`, booleans, numbers (64-bit floats), strings (immutable), lists, maps (any
  value except `nil` as a key), functions. Only `nil` and `false` are false.
- **Variables:** `let x = 1`. Globals live at the top level; everything else is lexically
  scoped. Assignment forms are `=`, `+=`, `-=`, `*=` and `/=`, including on elements (`m[k] += 1`).
- **Control flow:** `if / else if / else`, `while`, `for x in list`, `for c in "string"`,
  `for key in map`, `for i in a..b`, `break`, `continue`. Blocks always use braces.
- **Functions:** `fn name(a, b) { ... }` or the expression `fn(a) { ... }`. Functions are
  first-class closures that capture variables, not values. Each loop iteration gets a fresh loop
  variable, so closures made in a loop see their own value.
- **Operators:** `+ - * / %` (`+` also joins strings and lists; `%` takes the sign of the divisor),
  `== != < <= > >=` (numbers or strings), `and`, `or`, `!`, indexing `a[i]` (negative counts from
  the end), `m.key` as shorthand for `m["key"]`.
- **Statements** end at a new line, a `;`, or a closing brace. Inside `( )` and `[ ]`, new lines
  are ignored.
- **Built-in functions:** `print len push pop str num type range keys has remove join slice
  clock sqrt floor abs assert`.

Errors report the line, and runtime errors include a stack trace:

```
runtime error: cannot add number and string
  [line 1] in inner
  [line 2] in outer
  [line 4] in <script>
```

## How it works

| File | Contents |
|---|---|
| `src/compiler.c` | Lexer (with automatic statement ends at line breaks) and a single-pass Pratt parser that emits bytecode directly: no syntax tree |
| `src/vm.c` | The interpreter loop, calls and closures, the garbage collector, built-in functions |
| `src/object.c` | Values, strings (all interned), lists, hash tables, allocation |
| `src/debug.c` | Disassembler |
| `src/kestrel.h` | Shared types and the instruction set (an X-macro list of 50 opcodes) |

**Variables are resolved at compile time.** Locals become stack-slot numbers. Variables
captured by inner functions become *upvalues*: they point into the stack while the outer
function runs and are moved to the heap when it returns, so closures share them correctly.
Globals become indices into an array rather than hash-table lookups.

**Memory** is managed by a precise mark-and-sweep collector. The roots are the value stack, the
call frames, open upvalues, globals, and any functions still being compiled. Strings are interned,
so string equality and map lookups compare pointers. The intern table holds its strings weakly.

**Optimisations** (on by default, `--no-opt` turns them off):

- *Constant folding*: `60 * 60 * 24` compiles to `86400`, `"a" + "b"` to `"ab"`.
- *Superinstructions*, made by peephole rewriting as code is emitted:
  - a comparison followed by a conditional jump becomes one fused compare-and-branch (`JUMP_IF_NOT_LT`);
  - `x + 1` becomes `ADD_CONST`;
  - two consecutive local loads become `GET_LOCAL2`;
  - `for i in a..b` uses a dedicated `FOR_RANGE` instruction.
- *Dispatch*: the default build uses computed goto (a jump table of label addresses);
  `build/kestrel-switch` uses a plain `switch`.

Here is `fib`, with and without optimisations:

```
optimised                              --no-opt
GET_LOCAL       1                      GET_LOCAL       1
CONST           2                      CONST           2
JUMP_IF_NOT_LT  -> 11                  LT
GET_LOCAL       1                      JUMP_IF_FALSE   -> 12
RETURN                                 GET_LOCAL       1
GET_GLOBAL      fib                    RETURN
GET_LOCAL       1                      GET_GLOBAL      fib
SUB_CONST       1                      GET_LOCAL       1
CALL            1                      CONST           1
...                                    SUB
                                       CALL            1
                                       ...
```

## Testing

`tests/*.ks` are programs annotated with their expected output (`# expect: ...`) or expected
error (`# error: ...`). They cover arithmetic, control flow, closures (shared captures,
per-iteration loop variables, upvalues of upvalues), lists, maps (1,000 keys with deletions),
strings, errors and stack overflow. `make test` runs them four ways:

1. the default build;
2. the `switch`-dispatch build;
3. with optimisations off (so folding and superinstructions must not change any result);
4. with **`--gc-stress`**, which runs a full garbage collection before *every* allocation. Any
   object that isn't properly rooted gets freed and reused right away, so a missing root
   shows up as a crash instead of a rare heisenbug. This mode caught two real bugs during
   development: newly compiled functions and folded strings were briefly unreachable while
   their opcode was being emitted.

CI also runs the suite under AddressSanitizer and UndefinedBehaviorSanitizer on Linux, both
normally and with GC stress (except `gc.ks`, which is too slow with both at once).

## Benchmarks

Each benchmark is written in Kestrel, Python, Ruby and JavaScript, and all versions must print the
same result. Times are the best of 3 runs on an Apple Silicon laptop (Python 3.14.0, Ruby 2.6.10,
Node 22.23).

| Benchmark | What it does | Kestrel | Python 3.14 | Ruby 2.6 | Node, interpreter only | Node, JIT |
|---|---|---|---|---|---|---|
| fib | recursive fib(35), 30M calls | **0.50 s** | 0.52 | 0.61 | 0.56 | 0.08 |
| loop | 100M iterations of `total + i % 7` | 1.72 s | 3.50 | 2.66 | **0.85** | 0.10 |
| sieve | primes below 10M | 0.73 s | 1.80 | 0.99 | **0.64** | 0.19 |
| trees | 200 binary trees of depth 14 (GC heavy) | 0.54 s | 0.48 | 0.50 | **0.42** | 0.08 |
| strings | 3M string builds and map updates | 0.36 s | 0.45 | 0.57 | **0.31** | 0.18 |
| closures | 30M calls to a closure updating a captured variable | 0.70 s | 1.21 | 1.07 | **0.65** | 0.06 |

![Benchmarks](results/benchmarks.svg)

Kestrel beats CPython 3.14 on five of the six benchmarks, by up to 2.5× (sieve). It loses on the
allocation-heavy `trees`, where CPython's reference counting and small-object allocator win. V8's
Ignition interpreter (`node --jitless`) is faster still, most clearly on `loop`. A JIT compiler
is in another league altogether.

**What the optimisations buy** (same build, `--no-opt` against the default):

| | fib | loop | sieve | trees | strings | closures |
|---|---|---|---|---|---|---|
| no optimisations | 0.57 s | 2.74 s | 1.01 s | 0.58 s | 0.40 s | 1.01 s |
| optimised | 0.50 s | 1.72 s | 0.73 s | 0.54 s | 0.36 s | 0.70 s |
| speed-up | 1.14× | **1.59×** | 1.38× | 1.07× | 1.11× | 1.44× |

Superinstructions help most where the work is in tight loops of simple instructions. They
barely matter where the time goes to allocation (`trees`) or hashing (`strings`).

**Computed goto vs `switch`: no difference here.** The two builds are within 9% of each other,
and the `switch` build is actually ahead on `loop` (1.61 s against 1.72 s) and `closures` (0.64 s
against 0.70 s). Computed goto is
traditionally worth 15–25%, because each instruction gets its own indirect branch to predict.
On a recent Apple Silicon core with clang 17, the branch predictor handles the single `switch`
jump just as well. It's a good example of a classic optimisation that depends on the hardware.

## License

MIT. See [LICENSE](LICENSE).
