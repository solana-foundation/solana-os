#!/bin/sh
# Host test for predictive text (core/predict.c and the generated dictionary).
# CC picks the compiler (default cc); RUN what runs the result (e.g.
# CC=emcc RUN=node with Emscripten, where there is no native compiler).
# Everything it builds goes into a private directory of its own, removed on exit.
set -e
d=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/predict_test.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
out=$tmp/predict_test
[ -n "$RUN" ] && out=$out.js
${CC:-cc} -std=c11 -Wall -Wextra -Werror -O2 -o "$out" "$d/predict_test.c" "$d/../predict.c" "$d/../predict_dict.c"
$RUN "$out"
