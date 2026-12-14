#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later

# Simulated hits that cannot be digitised must not disappear silently. Feed
# the workflow an input with three hits of an unknown detector id and check
# that the job fails by default and names the count, and that it completes
# with a warning when on_error is 'warn'.
#
# The check runs once the job is over, so this also tests that the driver lets
# a fold over the job finish.
set -euo pipefail

build_dir=${1:-build}
source_dir=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

"$build_dir/make_test_input" "$work/input.root" 10 3

workflow() {
    cat > "$work/$1.jsonnet" <<JSONNET
(import '$source_dir/workflows/smoke.jsonnet') + {
  // The driver the production workflow uses, not the smoke test's generate_layers.
  driver: {
    cpp: 'rntuple_entries_driver',
    input_file: '$work/input.root',
    ntuple_name: 'events',
    layer: 'spill',
  },
  sources+: { rntuple_source+: { input_file: '$work/input.root' } },
  modules+: {
    digitise_hits+: { on_error: '$1' },
    digitised_output+: {
      rntuple_file: '$work/$1_output.root',
      histo_file: '$work/$1_validation.root',
      input_files: ['$work/input.root'],
    },
  },
}
JSONNET
}

# The count must not be the end of a larger number (13, 23, ...).
expected='(^|[^0-9])3 simulated hits have a detector id without a digitiser'

workflow fail
if phlex -c "$work/fail.jsonnet" > "$work/fail.log" 2>&1; then
    echo "the job succeeded although hits were left out" >&2
    exit 1
fi
if ! grep -qE "$expected" "$work/fail.log"; then
    echo "the failing job did not report the rejected hits:" >&2
    cat "$work/fail.log" >&2
    exit 1
fi

workflow warn
if ! phlex -c "$work/warn.jsonnet" > "$work/warn.log" 2>&1; then
    echo "the job failed although on_error is 'warn':" >&2
    cat "$work/warn.log" >&2
    exit 1
fi
if ! grep -qE "$expected" "$work/warn.log"; then
    echo "the job did not warn about the rejected hits:" >&2
    cat "$work/warn.log" >&2
    exit 1
fi

echo "Unknown-detector test OK"
