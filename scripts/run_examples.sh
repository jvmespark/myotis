#!/usr/bin/env bash
# scripts/run_examples.sh — smoke-test each .myo example.
#
set -e
cd "$(dirname "$0")/.."

BUILD=build
MYOTISC=$BUILD/myotisc
RUNNER=$(mktemp /tmp/myotis_runner.XXXXXX.c)
RUN=$(mktemp /tmp/myotis_run.XXXXXX)
trap "rm -f $RUNNER $RUN $RUN.s $RUN.o" EXIT

cat > "$RUNNER" <<'EOF'
#include <stdio.h>
extern int myotis_main(void);
int main(void) { printf("%d\n", myotis_main()); return 0; }
EOF

declare -A EXPECTED=(
  [fib]=55          # fib(10)
  [factorial]=3628800  # 10!
  [gcd]=6           # gcd(48, 18)
  [vec_add]=36      # sum_four(1,2,3,4 + 8,7,6,5) = 9*4
  [unroll]=28       # sum 0..7
  [ackermann]=9     # ack(2,3)
)

passed=0
failed=0

for ex in fib factorial gcd vec_add unroll ackermann; do
  printf "  %-15s " "$ex"
  # Rename `main` to `myotis_main` so we can link against the C runner.
  sed 's/fn main/fn myotis_main/' examples/$ex.myo > $RUN.myo
  # vec_add demonstrates the IR-level vectorizer;
  # disabled for the runtime check, uses scalar codegen
  flags=""
  [[ "$ex" == "vec_add" ]] && flags="--no-vec"
  $MYOTISC --target=x86 $flags $RUN.myo > $RUN.s 2>/dev/null
  if as $RUN.s -o $RUN.o 2>/dev/null && \
     gcc $RUNNER $RUN.o -o $RUN 2>/dev/null && \
     out=$($RUN 2>/dev/null); then
    if [[ "$out" == "${EXPECTED[$ex]}" ]]; then
      echo "OK ($out)"
      passed=$((passed+1))
    else
      echo "WRONG (got $out, want ${EXPECTED[$ex]})"
      failed=$((failed+1))
    fi
  else
    echo "BUILD FAILED"
    failed=$((failed+1))
  fi
  rm -f $RUN.myo
done

echo
echo "Passed: $passed   Failed: $failed"
exit $failed
