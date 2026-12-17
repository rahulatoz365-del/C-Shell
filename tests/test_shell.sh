#!/usr/bin/env bash
set -u

SHELL_BIN="${1:-./lsh_debug}"
PASS=0
FAIL=0
TMPDIR_TEST="$(mktemp -d)"
trap 'rm -rf "$TMPDIR_TEST"' EXIT

# Enforce strict ASan leak detection where supported
export ASAN_OPTIONS="detect_leaks=1:halt_on_error=1:abort_on_error=1"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"

run_case() {
    local name="$1"
    local input="$2"
    local expected_out="$3"
    local expected_rc="$4"

    local out err rc
    out="$(printf "%s\n" "$input" | timeout 5 "$SHELL_BIN" 2>"$TMPDIR_TEST/err.txt")"
    rc=$?
    err="$(cat "$TMPDIR_TEST/err.txt")"

    if [[ "$rc" -eq 124 ]]; then
        echo "[FAIL] $name -> TIMEOUT (possible hang or FD leak)"
        FAIL=$((FAIL + 1))
        return
    fi

    if [[ "$out" == "$expected_out" && "$rc" -eq "$expected_rc" ]]; then
        echo "[PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "[FAIL] $name"
        echo "  Expected rc=$expected_rc, got rc=$rc"
        echo "  Expected out: $(printf '%q' "$expected_out")"
        echo "  Actual out:   $(printf '%q' "$out")"
        if [[ -n "$err" ]]; then
            echo "  Stderr: $err"
        fi
        FAIL=$((FAIL + 1))
    fi
}

run_contains() {
    local name="$1"
    local input="$2"
    local substr="$3"
    local expected_rc="$4"

    local out rc
    out="$(printf "%s\n" "$input" | timeout 5 "$SHELL_BIN" 2>&1)"
    rc=$?

    if [[ "$rc" -eq 124 ]]; then
        echo "[FAIL] $name -> TIMEOUT"
        FAIL=$((FAIL + 1))
        return
    fi

    if [[ "$out" == *"$substr"* && "$rc" -eq "$expected_rc" ]]; then
        echo "[PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "[FAIL] $name"
        echo "  Expected rc=$expected_rc containing '$substr'"
        echo "  Got rc=$rc, output: $(printf '%q' "$out")"
        FAIL=$((FAIL + 1))
    fi
}

echo "=== Running C-Shell Safety-Proof & Regression Suite against $SHELL_BIN ==="

# 1. Basic commands & whitespace
run_case "basic echo" "echo hello world" "hello world" 0
run_case "blank lines and comments" $'\n   \n# just a comment\necho ok' "ok" 0
run_case "nonexistent command returns 127" "no_such_cmd_xyz_999" "" 127
run_case "shell survives failed command" $'no_such_cmd_xyz_999\necho alive' "alive" 0

# 2. Quoting & Escaping
run_case "double quotes preserve spaces" 'echo "hello   world"' "hello   world" 0
run_case "single quotes literal" "echo 'hello   world'" "hello   world" 0
run_case "escaped space" 'echo hello\ world' "hello world" 0
run_case "nested quotes" "echo \"it's fine\" 'say \"hi\"'" "it's fine say \"hi\"" 0
run_case "unclosed single quote syntax error" "echo 'unclosed" "" 2
run_case "unclosed double quote syntax error" 'echo "unclosed' "" 2
run_case "trailing backslash syntax error" 'echo trailing\' "" 2
run_case "operators without spaces" "echo hi|tr a-z A-Z" "HI" 0

# 3. Redirections
run_case "stdout overwrite >" "echo line1 > $TMPDIR_TEST/f1.txt; cat $TMPDIR_TEST/f1.txt" "line1" 0
run_case "stdout append >>" "echo a > $TMPDIR_TEST/f2.txt; echo b >> $TMPDIR_TEST/f2.txt; cat $TMPDIR_TEST/f2.txt" $'a\nb' 0
run_case "stdin redirection <" "echo from_in > $TMPDIR_TEST/in.txt; cat < $TMPDIR_TEST/in.txt" "from_in" 0
run_case "stderr redirection 2>" "ls $TMPDIR_TEST/nope_xyz 2> $TMPDIR_TEST/err.out; test -s $TMPDIR_TEST/err.out && echo captured" "captured" 0
run_case "stderr to stdout 2>&1" "ls $TMPDIR_TEST/nope_xyz > $TMPDIR_TEST/both.out 2>&1; test -s $TMPDIR_TEST/both.out && echo merged" "merged" 0
run_case "builtin redirection restores stdout" "help > $TMPDIR_TEST/help.out; echo after_builtin" "after_builtin" 0

# 4. Multi-stage pipelines
run_case "2-stage pipeline" "printf 'b\na\nc\n' | sort" $'a\nb\nc' 0
run_case "4-stage pipeline (FD leak check)" "printf 'b\na\nb\n' | sort | uniq -c | wc -l | tr -d ' '" "2" 0
run_case "pipeline exit status is last stage" "false | true" "" 0
run_case "pipeline exit status propagates failure" "true | false" "" 1
run_case "builtin inside pipeline" "help | grep -c 'Built-in'" "1" 0

# 5. Chaining & Exit Codes
run_case "semicolon chaining" "echo one; echo two" $'one\ntwo' 0
run_case "AND short-circuit on success" "true && echo yes" "yes" 0
run_case "AND short-circuit on failure" "false && echo no" "" 1
run_case "OR short-circuit on failure" "false || echo fallback" "fallback" 0
run_case "OR short-circuit on success" "true || echo skipped" "" 0
run_case "last exit code \$?" "false; echo \$?" "1" 0
run_case "exit with explicit code" "exit 42" "" 42
run_case "exit with invalid arg" "exit notanumber" "" 2

# 6. Environment, Tilde & Globbing
run_case "export and \$VAR expansion" "export LSH_TEST_VAR=hello123; echo \$LSH_TEST_VAR" "hello123" 0
run_case "braced \${VAR} expansion" "export LSH_X=foo; echo \${LSH_X}_bar" "foo_bar" 0
run_case "single quotes suppress \$VAR" "export LSH_X=foo; echo '\$LSH_X'" '$LSH_X' 0
run_case "double quotes allow \$VAR" 'export LSH_X=foo; echo "val=$LSH_X"' "val=foo" 0
run_case "unset removes variable" "export LSH_X=foo; unset LSH_X; echo x\${LSH_X}y" "xy" 0
run_case "wildcard globbing" "touch $TMPDIR_TEST/g1.tmp $TMPDIR_TEST/g2.tmp; echo $TMPDIR_TEST/g*.tmp" "$TMPDIR_TEST/g1.tmp $TMPDIR_TEST/g2.tmp" 0
run_case "quoted wildcard stays literal" "echo '$TMPDIR_TEST/g*.tmp'" "$TMPDIR_TEST/g*.tmp" 0

# 7. Built-ins: cd, cd -, time
run_case "cd and cd -" "cd $TMPDIR_TEST && cd / && cd - | grep -c '$TMPDIR_TEST'" "1" 0
run_contains "time builtin reports metrics" "time echo timed_ok" "real" 0

# 8. Parser syntax error safety (must not crash or leak)
run_case "syntax error leading pipe" "| echo hi" "" 2
run_case "syntax error trailing pipe" "echo hi |" "" 2
run_case "syntax error missing redir target" "echo hi >" "" 2
run_case "syntax error trailing &&" "echo hi &&" "" 2
run_case "syntax error trailing ||" "echo hi ||" "" 2

# 9. Background job execution & reaping
run_case "background job does not hang" "sleep 0.05 & echo immediate" "immediate" 0

# 10. Script execution mode
cat > "$TMPDIR_TEST/script.sh" << 'EOF'
# Script test
export SCRIPT_VAR=works
echo "script: $SCRIPT_VAR"
exit 7
EOF
script_out="$(timeout 5 "$SHELL_BIN" "$TMPDIR_TEST/script.sh" 2>"$TMPDIR_TEST/script_err.txt")"
script_rc=$?
if [[ "$script_out" == "script: works" && "$script_rc" -eq 7 ]]; then
    echo "[PASS] script execution mode"
    PASS=$((PASS + 1))
else
    echo "[FAIL] script execution mode (rc=$script_rc, out='$script_out')"
    FAIL=$((FAIL + 1))
fi

echo "================================================================="
echo "RESULTS: $PASS passed, $FAIL failed"
[[ "$FAIL" -eq 0 ]]
