# wasmjit

A minimal WebAssembly to x86_64 JIT compiler in C.

## Features

- Decodes core WebAssembly modules
- Compiles functions to native x86_64 code
- Executes real wasm modules

## Build

```
make
```

## Test

```
test "$(./wasmjit tests/add.wasm add)" = "0"
```

## Limits

- Supports a small subset of WebAssembly instructions
- No SIMD, threads, or garbage collection
- Linux x86_64 only

## Showcase

```
$ ./wasmjit tests/add.wasm add
0
```
