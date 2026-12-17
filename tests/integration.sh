#!/bin/sh
set -eu
BIN=${1:-./wasmjit}
DIR=${2:-tests/fixtures}
fail() { echo "integration: $*" >&2; exit 1; }
expect() {
    mod=$1
    fn=$2
    shift 2
    want=""
    n=$#
    if [ "$n" -gt 0 ]; then
        eval "want=\${$n}"
    fi
    # drop the trailing expected value from the argument list
    i=1
    args=""
    while [ "$i" -lt "$n" ]; do
        eval "a=\${$i}"
        args="$args $a"
        i=$((i + 1))
    done
    # shellcheck disable=SC2086
    got=$("$BIN" run "$DIR/$mod" "$fn" $args 2>/dev/null) || fail "$mod $fn failed"
    [ "$got" = "$want" ] || fail "$mod $fn: got '$got', expected '$want'"
}

expect add.wasm add 20 22 42
expect add.wasm add -5 3 -2
expect fib.wasm fib 10 55
expect fib.wasm fib 20 6765
expect fact.wasm fact 10 3628800
expect control.wasm sign -5 -1
expect control.wasm sign 7 1
expect control.wasm sw 0 10
expect control.wasm sw 1 20
expect control.wasm sw 9 0
expect control.wasm wrap5 10 15
expect control.wasm max 3 9 9
expect control.wasm is_even 8 1
expect calls.wasm f2 41 86
expect i64.wasm divs -100 7 -14
expect i64.wasm ext -5 -5
expect globals.wasm inc 6
expect mem.wasm mem_size 65536
expect mem.wasm sum 16 5 532
expect mem.wasm grow 1 1
expect traps.wasm div 100 7 14

# Imported host function prints and returns its argument.
out=$("$BIN" run "$DIR/import.wasm" twice 41)
[ "$out" = "42
42" ] || fail "import.wasm twice output: '$out'"

# Traps are reported with a clear message and a non-zero exit code.
if "$BIN" run "$DIR/traps.wasm" div 1 0 >/dev/null 2>&1; then fail "div by zero did not trap"; fi
if "$BIN" run "$DIR/traps.wasm" div 1 0 2>&1 | grep -q 'integer divide by zero'; then :; else
    fail "missing div trap message"
fi
if "$BIN" run "$DIR/traps.wasm" oob >/dev/null 2>&1; then fail "oob did not trap"; fi
if "$BIN" run "$DIR/traps.wasm" oob 2>&1 | grep -q 'out of bounds'; then :; else
    fail "missing oob trap message"
fi
if "$BIN" run "$DIR/traps.wasm" unreach >/dev/null 2>&1; then fail "unreachable did not trap"; fi
if "$BIN" run "$DIR/traps.wasm" overflow >/dev/null 2>&1; then fail "overflow did not trap"; fi

# Errors: corrupt module, missing function, wrong argument count, unknown command.
if "$BIN" run "$DIR/corrupt.wasm" add >/dev/null 2>&1; then fail "corrupt module accepted"; fi
if "$BIN" run "$DIR/add.wasm" nosuchfunc >/dev/null 2>&1; then fail "missing func accepted"; fi
if "$BIN" run "$DIR/add.wasm" add 1 >/dev/null 2>&1; then fail "missing arg accepted"; fi
if "$BIN" run "$DIR/add.wasm" add 1 2 3 >/dev/null 2>&1; then fail "extra arg accepted"; fi
if "$BIN" run "$DIR/add.wasm" add x y >/dev/null 2>&1; then fail "non-numeric arg accepted"; fi
if "$BIN" run "$DIR/does-not-exist.wasm" add >/dev/null 2>&1; then fail "missing file accepted"; fi
if "$BIN" bogus >/dev/null 2>&1; then fail "unknown command accepted"; fi
rc=0
"$BIN" >/dev/null 2>&1 || rc=$?
[ "$rc" = "2" ] || fail "usage exit code $rc"

# info and bench.
"$BIN" info "$DIR/fib.wasm" | grep -q 'functions=1 imports=0' || fail "info output"
"$BIN" info "$DIR/mem.wasm" | grep -q 'exports=6' || fail "info exports"
"$BIN" bench "$DIR/fib.wasm" fib 5 20 | grep -q 'result=6765' || fail "bench result"
"$BIN" bench "$DIR/fib.wasm" fib 5 20 | grep -q 'jit_ms=' || fail "bench jit time"

echo "wasmjit integration tests passed"
