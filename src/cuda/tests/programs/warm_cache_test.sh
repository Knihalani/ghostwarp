#!/bin/bash
# Runs a program several times with one code cache, the first time empty. With a warm cache the program ends long before the background compiler has
# finished, which must neither hang nor crash it, nor make a compilation fail. usage: warm_cache_test.sh <program>
set -u
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
export GW_CACHE=$dir/cache
unset "${!GW_LOCK_@}"  # set by tools/cpu-lock; the engine reports them as unknown, and here every message counts as a failure
for run in 1 2 3 4 5 6; do
  timeout 15 "$1" > "$dir/out" 2> "$dir/err"
  status=$?
  if [ $status -ne 0 ] || grep -q "ghostwarp:" "$dir/err"; then
    echo "run $run: exit code $status"
    cat "$dir/out" "$dir/err"
    exit 1
  fi
done
echo ok
