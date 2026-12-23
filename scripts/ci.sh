#!/usr/bin/env bash
# Runs a command and, when it fails, repeats the lines that explain why as
# GitHub annotations, so the reason shows on the summary page of the run.
"$@" 2>&1 | tee "${RUNNER_TEMP:-/tmp}/ci-step.log"
code=${PIPESTATUS[0]}
if [ "$code" != 0 ]; then
  grep -aE "error|undefined|^(FAIL|ERROR)|expected|Error 1" "${RUNNER_TEMP:-/tmp}/ci-step.log" | tail -8 | sed 's/^/::error::/'
fi
exit "$code"
