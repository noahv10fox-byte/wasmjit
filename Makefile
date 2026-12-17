CC ?= gcc
ASAN ?= 0
LDFLAGS ?=

ifeq ($(ASAN),1)
  BUILD := build-asan
  CFLAGS := -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
            -Wall -Wextra -Wpedantic -std=c11 -Iinclude
  LDFLAGS += -fsanitize=address,undefined
else
  BUILD := build
  CFLAGS ?= -O2 -g -Wall -Wextra -Wpedantic -std=c11 -Iinclude
endif

SRC := src/leb.c src/module.c src/x86.c src/jit.c src/vm.c
OBJ := $(patsubst src/%.c,$(BUILD)/%.o,$(SRC))
LIB := $(BUILD)/libwasmjit.a

all: wasmjit

wasmjit: $(OBJ) $(BUILD)/main.o
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

$(LIB): $(OBJ)
	ar rcs $@ $^

$(BUILD)/%.o: src/%.c include/wasmjit.h src/wasm_internal.h src/x86.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD):
	mkdir -p $(BUILD)

test_wasmjit: tests/test_wasmjit.c $(LIB) include/wasmjit.h
	$(CC) $(CFLAGS) tests/test_wasmjit.c $(LIB) -o $(BUILD)/test_wasmjit $(LDFLAGS)

test_fuzz: tests/test_fuzz.c $(LIB) include/wasmjit.h
	$(CC) $(CFLAGS) tests/test_fuzz.c $(LIB) -o $(BUILD)/test_fuzz $(LDFLAGS)

gen_fixtures: tests/gen_fixtures.c $(LIB) include/wasmjit.h
	$(CC) $(CFLAGS) tests/gen_fixtures.c $(LIB) -o $(BUILD)/gen_fixtures $(LDFLAGS)

fixtures: gen_fixtures
	./$(BUILD)/gen_fixtures tests/fixtures

test: wasmjit test_wasmjit test_fuzz gen_fixtures
	./$(BUILD)/test_wasmjit
	rm -rf tests/fixtures && mkdir -p tests/fixtures && ./$(BUILD)/gen_fixtures tests/fixtures
	sh tests/integration.sh ./wasmjit tests/fixtures

fuzz: test_fuzz
	./$(BUILD)/test_fuzz

bench: wasmjit fixtures
	./wasmjit bench tests/fixtures/fib.wasm fib 50 30

clean:
	rm -rf build build-asan wasmjit test_wasmjit test_fuzz gen_fixtures

.PHONY: all test fuzz bench fixtures clean
