#!/usr/bin/env bash
#
# Shared source/package evidence assertions. The script fails closed when the
# selected dependency regime or the Meson test inventory is inconsistent.

set -euo pipefail

usage() {
  echo "usage: $0 --regime legacy|successor [--plugin FILE] [--testlog FILE] [--summary FILE]" >&2
}

regime=
plugin=
testlog=
summary="${GITHUB_STEP_SUMMARY:-}"
while (($#)); do
  case "$1" in
    --regime) regime="${2:-}"; shift 2 ;;
    --plugin) plugin="${2:-}"; shift 2 ;;
    --testlog) testlog="${2:-}"; shift 2 ;;
    --summary) summary="${2:-}"; shift 2 ;;
    *) usage; exit 64 ;;
  esac
done
if [[ "$regime" != legacy && "$regime" != successor ]]; then
  usage
  exit 64
fi

failures=0
record() {
  printf '%s=%s\n' "$1" "$2"
}
expect_present() {
  if ! command -v "$1" >/dev/null 2>&1; then
    echo "required helper is absent: $1" >&2
    failures=$((failures + 1))
  fi
}
expect_absent() {
  if command -v "$1" >/dev/null 2>&1; then
    echo "forbidden helper is present: $1" >&2
    failures=$((failures + 1))
  fi
}

if [[ "$regime" == legacy ]]; then
  pkg-config --exists exo-2 || failures=$((failures + 1))
  expect_present exo-open
  expect_present exo-desktop-item-edit
else
  if pkg-config --exists exo-2; then
    echo "successor environment exposes exo-2.pc" >&2
    failures=$((failures + 1))
  fi
  expect_absent exo-open
  expect_absent exo-desktop-item-edit
  expect_present xfce-open
  expect_present xfce-desktop-item-edit
fi

if [[ -n "$plugin" ]]; then
  if [[ ! -f "$plugin" ]]; then
    echo "plugin not found: $plugin" >&2
    failures=$((failures + 1))
  elif [[ "$regime" == successor ]]; then
    if readelf -d "$plugin" | grep -Eiq 'NEEDED.*exo'; then
      echo "successor plugin links Exo" >&2
      failures=$((failures + 1))
    fi
    if nm -D --undefined-only "$plugin" | grep -Eiq '(^|[[:space:]])exo_'; then
      echo "successor plugin has unresolved Exo symbols" >&2
      failures=$((failures + 1))
    fi
  fi
fi

configured=0
disabled=0
executed=0
skipped=0
failed=0
timed_out=0
if [[ -n "$testlog" ]]; then
  if [[ ! -f "$testlog" ]]; then
    echo "Meson test log not found: $testlog" >&2
    failures=$((failures + 1))
  else
    # The runner exports the configured inventory before running the suite.
    # An RPM build copies both machine files beside the retained text log.
    logs="$(dirname "$testlog")"
    inventory="${testlog}.selection"
    results="${testlog}.json"
    if [[ ! -e "$inventory" && "$(basename "$testlog")" == testlog.txt ]]; then
      inventory="$logs/../meson-info/intro-tests.json"
      results="$logs/testlog.json"
    fi
    metrics="$(dirname "$0")/../../tests/test_suite_metrics.py"
    report="$(python3 "$metrics" --verify "$inventory" "$results")" || failures=$((failures + 1))
    if [[ -n "$report" ]]; then
      printf '%s\n' "$report"
      read -r configured executed skipped failed timed_out < <(
        python3 - "$inventory" "$report" <<'PYTHON'
import json
import sys
from pathlib import Path

data = json.loads(sys.argv[2])
rows = data["results"]
print(len(json.loads(Path(sys.argv[1]).read_text())), len(rows),
      len(data["declared_skips"]),
      sum(not row.endswith(("=OK", "=TIMEOUT")) and "=SKIP " not in row for row in rows),
      sum(row.endswith("=TIMEOUT") for row in rows))
PYTHON
      )
    fi
  fi
fi

evidence="$(
  record regime "$regime"
  record configured "$configured"
  record disabled "$disabled"
  record executed "$executed"
  record skipped "$skipped"
  record failed "$failed"
  record timed_out "$timed_out"
  record outcome "$([[ "$failures" == 0 ]] && echo pass || echo fail)"
)"
printf '%s\n' "$evidence"
if [[ -n "$summary" ]]; then
  {
    printf '### Dependency regime evidence\n\n'
    printf '```text\n%s\n```\n' "$evidence"
  } >>"$summary"
fi
exit "$([[ "$failures" == 0 ]] && echo 0 || echo 1)"
