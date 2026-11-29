#!/usr/bin/env bash
# The 8 framedump cases. Compares the WHOLE stdout and the exit status.
# Last line: "tests: <p> passed, <f> failed"; exits 1 if anything failed.
set -u
cd "$(dirname "$0")/.."          # run from week12/

passed=0
failed=0

# check NAME EXPECTED_STATUS EXPECTED_STDOUT  (input arrives on stdin)
check() {
    name=$1
    want_status=$2
    want_out=$3
    got_out=$(./framedump)
    got_status=$?
    if [ "$got_out" = "$want_out" ] && [ "$got_status" -eq "$want_status" ]; then
        echo "PASS $name"
        passed=$((passed + 1))
    else
        echo "FAIL $name: status $got_status (want $want_status)"
        echo "  got:  $(printf '%s' "$got_out" | tr '\n' '|')"
        echo "  want: $(printf '%s' "$want_out" | tr '\n' '|')"
        failed=$((failed + 1))
    fi
}

NL='
'

check good 0 "OK type=0x12 payload_len=0${NL}rejected: 0" < tests/good.bin
check badmagic 2 "REJECT reason=magic${NL}rejected: 1" < tests/badmagic.bin
check badversion 2 "REJECT reason=version got=2${NL}rejected: 1" < tests/badversion.bin
check huge 2 "REJECT reason=payload_len got=65537 max=65536${NL}rejected: 1" < tests/huge.bin
check evil 2 "REJECT reason=payload_len got=4294967295 max=65536${NL}rejected: 1" < tests/evil.bin
check trunc 2 "REJECT reason=truncated want=4 got=2${NL}rejected: 1" < tests/trunc.bin
check unknown 0 "IGNORE type=0x7f payload_len=0${NL}rejected: 0" < tests/unknown.bin
# Process substitution, not a pipe: a pipe would run check in a subshell
# and its passed/failed counts would be lost.
check good+good 0 \
    "OK type=0x12 payload_len=0${NL}OK type=0x12 payload_len=0${NL}rejected: 0" \
    < <(cat tests/good.bin tests/good.bin)

echo "tests: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
