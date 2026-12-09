CC ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wno-unused-parameter -D_POSIX_C_SOURCE=200809L
SRC = src/main.c src/compiler.c src/vm.c src/object.c src/debug.c
HDR = src/kestrel.h

all: build/kestrel build/kestrel-switch

# computed-goto dispatch (the default)
build/kestrel: $(SRC) $(HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -DCOMPUTED_GOTO -o $@ $(SRC) -lm

# the same VM with a plain switch, for comparison
build/kestrel-switch: $(SRC) $(HDR)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

# address and undefined-behaviour sanitisers, for the test suite
build/kestrel-asan: $(SRC) $(HDR)
	@mkdir -p build
	$(CC) -O1 -g -std=c11 -Wall -D_POSIX_C_SOURCE=200809L -DCOMPUTED_GOTO -fsanitize=address,undefined -fno-omit-frame-pointer -o $@ $(SRC) -lm

test: build/kestrel build/kestrel-switch
	python3 tests/run.py build/kestrel
	python3 tests/run.py build/kestrel-switch
	python3 tests/run.py build/kestrel --no-opt
	python3 tests/run.py build/kestrel --gc-stress

# the tests under AddressSanitizer and UndefinedBehaviorSanitizer (run in CI on Linux)
test-asan: build/kestrel-asan
	python3 tests/run.py build/kestrel-asan
	# gc.ks allocates so much that collecting before every allocation under ASan takes too long
	python3 tests/run.py build/kestrel-asan --gc-stress --exclude=gc.ks

clean:
	rm -rf build

.PHONY: all test test-asan clean
