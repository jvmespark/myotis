#!/usr/bin/env bash
# scripts/run_tests.sh
set -e
cd "$(dirname "$0")/.."

if [[ ! -d build ]]; then
  cmake -S . -B build
fi
cmake --build build -j2

echo
echo "=== Unit tests ==="
for t in test_lexer test_parser test_dominance test_mem2reg test_constfold; do
  if build/tests/$t; then
    :
  else
    echo "FAIL: $t"
    exit 1
  fi
done

echo
echo "=== Integration tests ==="
build/tests/test_pipeline

echo
echo "=== End-to-end execution ==="
./scripts/run_examples.sh

echo
echo "All tests passed."
