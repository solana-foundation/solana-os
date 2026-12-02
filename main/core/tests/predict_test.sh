#!/bin/sh
# Host test for predictive text (core/predict.c and the generated dictionary).
# CC picks the compiler (default cc); RUN what runs the result (e.g.
# CC=emcc RUN=node with Emscripten, where there is no native compiler).
set -e
d=$(cd "$(dirname "$0")" && pwd)
out=${TMPDIR:-/tmp}/predict_test.$$
[ -n "$RUN" ] && out=$out.js
${CC:-cc} -std=c11 -Wall -Wextra -Werror -O2 -o "$out" "$d/predict_test.c" "$d/../predict.c" "$d/../predict_dict.c"
r=0
$RUN "$out" || r=$?
rm -f "$out" "${out%.js}.wasm"
exit $r
