#!/bin/sh
set -e
make
out=$(./wasmjit tests/add.wasm add)
echo "$out"
test "$out" = "0"
