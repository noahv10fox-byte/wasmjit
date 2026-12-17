CC ?= gcc
CFLAGS ?= -O1 -Wall -Wextra -Iinclude
all: wasmjit
wasmjit: src/wasmjit.c src/main.c include/wasmjit.h
	$(CC) $(CFLAGS) src/wasmjit.c src/main.c -o wasmjit
clean:
	rm -f wasmjit
