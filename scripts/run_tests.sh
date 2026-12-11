#!/usr/bin/env bash
# Regression runner: every tests/*.v must reproduce tests/*.expected exactly,
# and every tests/errors/*.v must fail with the message in its first line.
set -u
VSIM=${1:-build/vsim}
cd "$(dirname "$0")/../tests" || exit 1
case "$VSIM" in /*) ;; *) VSIM="../$VSIM" ;; esac

pass=0; fail=0
for src in *.v; do
  name=${src%.v}
  actual=$(timeout 20 "$VSIM" "$src" 2>&1)
  if [ "$actual" == "$(cat "$name.expected")" ]; then
    pass=$((pass + 1)); echo "ok    $name"
  else
    fail=$((fail + 1)); echo "FAIL  $name"
    diff <(echo "$actual") "$name.expected" | head -20
  fi
done
rm -f ./*.vcd

for src in errors/*.v; do
  want=$(head -1 "$src" | sed 's#^// expect-error: ##')
  actual=$(timeout 20 "$VSIM" "$src" 2>&1)
  status=$?
  if [ $status -ne 0 ] && [[ "$actual" == *"$want"* ]]; then
    pass=$((pass + 1)); echo "ok    $src"
  else
    fail=$((fail + 1)); echo "FAIL  $src (wanted: $want, got: $actual)"
  fi
done

echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
