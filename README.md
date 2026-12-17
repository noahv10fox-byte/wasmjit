# wasmjit

A baseline x86-64 JIT compiler and runtime for a practical subset of
WebAssembly, written in C11. It parses `.wasm` modules from scratch, compiles
each function directly to x86-64 machine code in an `mmap`ed executable page,
and runs them with a small value-stack calling convention.

## Features

- Module parser for the WebAssembly binary format: type, import, function,
  memory, global, export, code and data sections. Custom sections and
  table/element/start sections are skipped. Corrupt headers, truncated
  sections, duplicate sections, bad LEB128 integers, missing `end` markers,
  oversized locals and type mismatches are rejected with a message.
- x86-64 code generator (`src/x86.c`) and JIT (`src/jit.c`):
  - control flow: `block`, `loop`, `if`/`else`/`end`, `br`, `br_if`,
    `br_table`, `return`, `call` (direct, including recursive calls), `unreachable`, `nop`;
  - stack and variables: `drop`, `select`, `local.get/set/tee`,
    `global.get/set`;
  - linear memory with bounds checks on every access: `i32.load`, `i64.load`,
    `i32.load8_s/u`, `i32.load16_s/u`, `i32.store`, `i64.store`,
    `i32.store8`, `i32.store16`, `memory.size`, `memory.grow`, active data
    segments;
  - i32 and i64 comparisons, arithmetic, shifts, rotates, division and
    remainder (with divide-by-zero and `INT_MIN / -1` traps), `i32.wrap_i64`,
    `i64.extend_i32_s/u`.
- Host imports: `env.print` (`(i32) -> i32`, prints the value to stdout) and
  `env.mem_size` (`() -> i32`).
- Runtime traps: unreachable, divide by zero, integer overflow, out of bounds
  memory access, call depth limit (100 frames) and stack exhaustion. A trapped
  call unwinds cleanly and the instance can be called again.
- Isolated instances: each `wasm_instantiate` gets its own stack, memory and
  globals, while compiled code is shared.
- C API in `include/wasmjit.h`, plus a CLI: `run`, `info` and `bench`.
- Compile-time validation: the JIT checks operand stack heights, local/global
  indexes, branch depths, `if` result rules and memory presence, so malformed
  bodies fail at `wasm_jit` instead of producing bad machine code.

## Layout

```
include/wasmjit.h     public API
src/x86.h, src/x86.c  x86-64 instruction encoder
src/leb.c             LEB128 readers (u32, i32, i64)
src/module.c          wasm binary parser and validator
src/jit.c             stack-machine to x86-64 compiler
src/vm.c              instances, calls, traps, host imports, introspection
src/main.c            CLI (run, info, bench)
src/wasm_internal.h   internal structures shared by the above
tests/wasm_builder.h  helper that assembles wasm binaries in memory
tests/test_modules.h  fixture modules built with the helper
tests/test_wasmjit.c  unit tests
tests/gen_fixtures.c  writes tests/fixtures/*.wasm
tests/test_fuzz.c     mutation fuzzer for parser, JIT and runtime
tests/integration.sh  CLI integration tests
```

The old `wasmjit_part*.c` split has been replaced by these modules.

## Build and test

```
make                      # build ./wasmjit
make test                 # unit tests + generated fixtures + CLI integration
make ASAN=1 test fuzz     # ASan + UBSan run of all tests and the fuzzer
make bench                # fib(30) x50 benchmark
```

CI runs `make test`, `make ASAN=1 test fuzz` and `make bench` on pushes to
`main` and on `v*` tags.

## Usage

```
wasmjit run <module.wasm> [func] [args...]
wasmjit info <module.wasm>
wasmjit bench <module.wasm> <func> <iterations> [args...]
```

If `func` is omitted, `run` uses the first exported zero-argument function.
Arguments are integers (decimal or `0x` hex) passed as raw 64-bit slots; i32
parameters use the low 32 bits. `run` prints the i32 result as a signed
decimal number. Traps print `trap: <name>` on stderr and exit with status 1.

## Showcase

```
$ ./wasmjit info tests/fixtures/fib.wasm
functions=1 imports=0 globals=0 exports=1 code_bytes=4096
export fib -> func[0] params=1 results=1
$ ./wasmjit run tests/fixtures/fib.wasm fib 10
55
$ ./wasmjit run tests/fixtures/fib.wasm fib 30
832040
$ ./wasmjit run tests/fixtures/fact.wasm fact 10
3628800
$ ./wasmjit run tests/fixtures/control.wasm sw 1
20
$ ./wasmjit run tests/fixtures/mem.wasm sum 16 5
532
$ ./wasmjit run tests/fixtures/import.wasm twice 41
42
42
$ ./wasmjit run tests/fixtures/traps.wasm div 1 0
trap: integer divide by zero
$ echo $?
1
$ ./wasmjit run tests/fixtures/corrupt.wasm add
load failed: cannot read or validate tests/fixtures/corrupt.wasm
```

The unit tests cover 140 checks: all fixtures above, i64 arithmetic and
conversions, memory growth and boundary accesses, traps and recovery after a
trap, separate instances sharing one compiled module, wrong arity and unknown
exports, and a list of malformed modules (bad magic/version, truncated
sections, unknown or duplicated sections, unsupported imports, missing code
sections, bad type indexes, bad opcodes, locals out of range, stack underflow,
branch targets out of range, trailing bytes after `end`, invalid LEB bytes),
plus 200 generated garbage inputs. The fuzzer mutates every fixture module and
runs parse, JIT, instantiate and up to four calls under ASan/UBSan:

```
$ make ASAN=1 fuzz
./build-asan/test_fuzz
wasmjit fuzz passed: 400 iterations, 48 loaded, 14 jitted, 8 calls
```

(Fuzz counters depend on the random seed fixed in the source; most mutants are
rejected by the parser, which is the expected outcome.)

## Benchmark

Measured with the CLI `bench` command on a shared 2 vCPU Linux VM, gcc 13.3,
`-O2`, single thread:

```
$ ./wasmjit bench tests/fixtures/fib.wasm fib 50 30
jit_ms=0.167 functions=1 code_bytes=4096 calls=50 ns_per_call=19957740.7 result=832040
$ ./wasmjit bench tests/fixtures/add.wasm add 2000000 20 22
jit_ms=0.072 functions=1 code_bytes=4096 calls=2000000 ns_per_call=144.0 result=42
$ ./wasmjit bench tests/fixtures/fact.wasm fact 200000 10
jit_ms=0.166 functions=1 code_bytes=4096 calls=200000 ns_per_call=184.9 result=3628800
$ ./wasmjit bench tests/fixtures/calls.wasm f2 500000 41
jit_ms=0.105 functions=2 code_bytes=8192 calls=500000 ns_per_call=156.9 result=86
```

A call crossing the C ABI (from `wasm_call` into compiled code) costs about
145 ns for `add`, of which most is argument/result copying and the `vm->sp`
update. Recursive `fib(30)` takes about 20 ms because each recursive call
saves/restores registers and moves the result through the shared value stack;
it is not a competitive native-code benchmark, just proof that real recursive
wasm executes as native code. `code_bytes` reports the `mmap` page size per
function (4 KiB), not the exact number of emitted bytes.

## Limits

- Only the i32 and i64 types. No floats, SIMD, threads, atomics, GC,
  exceptions, tail calls, multi-value blocks/locals, bulk memory, reference
  types, tables, `call_indirect`, `start` functions or passive data segments.
- x86-64 Linux (SysV ABI) only. The generated code is RWX while running
  (mprotect RW then RX after compilation); W^X switching per call is not
  implemented and there is no signal-based guard page for out-of-bounds
  memory (checks are inlined instead).
- Host imports are fixed: only `env.print` and `env.mem_size`. There is no
  API to register arbitrary host functions yet.
- Locals other than parameters are only zero-initialised when the JIT
  prologue runs; the API does not allow setting them before a call.
- Each function is limited to 512 locals, 8 arguments, one result, 100 call
  frames, 2048 operand stack entries and 256 memory pages (16 MiB). The value
  stack is a fixed 65536-slot array inside each instance.
- `wasm_jit` compiles all functions eagerly; a body with more than 512 nested
  control frames is rejected. Unreachable code is only skipped, not type
  checked.
- `wasm_call` takes raw `uint64_t` slots; it does not know the wasm types of
  the arguments beyond truncating i32 parameters. CLI output only prints i32
  results (`i64` results are printed truncated to the low 32 bits).
- `wasm_load` caps module files at 64 MiB and the parser caps section counts
  (1024 types, 64 imports, 4096 exports, 4096 data segments).
- The module parser performs structural validation but not full WebAssembly
  validation (for example, unreachable code and polymorphic stack rules are
  simplified), so it accepts some modules a spec-compliant engine would reject.
- The fuzzer is a simple byte-mutation loop in-process; there is no coverage
  guidance and no libFuzzer/AFL harness.

## License

MIT. See `LICENSE`.
