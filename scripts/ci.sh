#!/usr/bin/env bash
# Runs a command and, when it fails, repeats the end of its output as a GitHub
# annotation, so the reason shows on the summary page of the run.
log="${RUNNER_TEMP:-/tmp}/ci-step.log"
"$@" 2>&1 | tee "$log"
code=${PIPESTATUS[0]}
if [ "$code" != 0 ]; then
  echo "::error::$(grep -av '^\(gcc\|cc\|clang\) ' "$log" | tail -c 12000 | tr -d '\r' | sed 's/%/%25/g' | awk '{printf "%s%%0A", $0}')"
fi
exit "$code"
