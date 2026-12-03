#!/usr/bin/env bash
#
# mayhem/test.sh — RUN this repo's OWN functional test suite (already built by mayhem/build.sh).
# exit 0 = pass. EDIT per repo. PATCH-grade oracle: after an agent patches the source, the grader
# rebuilds (build.sh) then runs this. DELETE this file if the repo has no meaningful tests.
#
# IMPORTANT:
#  * Must assert BEHAVIOR/OUTPUT, not just exit status. The oracle has to check asserted values /
#    golden-output diffs / known-answer results — so a PATCH that "fixes" a bug by making the program
#    exit(0) (or any no-op) FAILS here. Running inputs and checking only "exit 0 / didn't crash" is
#    NOT a functional test (it's trivially reward-hackable) — use the project's real assertion suite.
#  * Do NOT build here — mayhem/build.sh already compiled the test suite (with the project's normal
#    flags). This script only RUNS the pre-built tests and reports counts. If the test runner is
#    missing, that's a build.sh bug — fail loudly rather than silently rebuilding.
#  * REQUIRED OUTPUT — a CTRF (https://ctrf.io) summary so Mayhem/the PATCH grader reads the counts:
#      - writes a CTRF JSON report to ${CTRF_REPORT:-$SRC/ctrf-report.json}, and
#      - prints a one-line `CTRF {...}` marker to stdout (same JSON, compact).
#    Only `results.summary` (with tests/passed/failed/pending/skipped/other) is required.
#    Use the emit_ctrf helper below; it computes tests = passed+failed+skipped and sets the exit
#    code (0 iff failed==0). Map your framework's output to passed/failed/skipped.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${MAYHEM_JOBS:=$(nproc)}"   # build parallelism; env-overridable, falls back to nproc (use -j"$MAYHEM_JOBS")
cd "$SRC"

# emit_ctrf <tool> <passed> <failed> [skipped] [pending] [other]
# Writes a CTRF report (file + stdout `CTRF {...}` marker) and returns non-zero iff failed>0.
emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

# Runs miniob's googletest unit suite (built by mayhem/build.sh into build_test/) through ctest and
# counts gtest's own per-case results from its XML reports: a case passes only if gtest ran it and
# recorded no failure, and a ctest test that writes no report counts as failed.
# Excluded (counted as skipped): bplus_tree_log_test and mvcc_trx_log_test abort and
# disk_log_handler_test runs past 120 s in this image, on an unmodified upstream tree; md5_test and
# pidfile_test are not gtest programs (their own main(), no assertions to count).
EXCLUDE='^(bplus_tree_log_test|disk_log_handler_test|mvcc_trx_log_test|md5_test|pidfile_test)$'
N_EXCLUDED=5
BT="$SRC/build_test"
if [ ! -f "$BT/CTestTestfile.cmake" ]; then
  echo "build_test/ is missing: mayhem/build.sh did not build the unit tests" >&2
  emit_ctrf "gtest" 0 1 0; exit 1
fi
XML="$(mktemp -d "${TMPDIR:-/tmp}/miniob-gtest.XXXXXX")"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/miniob-ut.XXXXXX")"
names=$(cd "$BT" && ctest -N -E "$EXCLUDE" | sed -n 's/^ *Test *#[0-9]*: *//p')
(cd "$BT" && GTEST_OUTPUT="xml:$XML/" ctest -j"$MAYHEM_JOBS" --timeout 300 -E "$EXCLUDE" --output-on-failure) \
  > "$WORK/ctest.log" 2>&1
tail -15 "$WORK/ctest.log"
passed=0; failed=0
for n in $names; do
  f="$XML/$n.xml"
  if [ ! -s "$f" ]; then
    echo "FAIL $n: no gtest report" >&2; failed=$((failed + 1)); continue
  fi
  # one <testcase> element per gtest case; a failing case carries a <failure> child
  total_n=$(grep -c '<testcase ' "$f" || true)
  fail_n=$(grep -o 'failures="[0-9]*"' "$f" | head -1 | grep -o '[0-9]*' || echo 0)
  skip_n=$(grep -c 'result="skipped"' "$f" || true)
  if [ "$total_n" -eq 0 ]; then
    echo "FAIL $n: report lists no test cases" >&2; failed=$((failed + 1)); continue
  fi
  passed=$((passed + total_n - fail_n - skip_n)); failed=$((failed + fail_n))
done
rm -rf "$XML" "$WORK"
emit_ctrf "gtest" "$passed" "$failed" "$N_EXCLUDED"
