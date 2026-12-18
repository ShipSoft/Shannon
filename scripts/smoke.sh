#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later

# Quick smoke test for CI: generate a small simulation-like input, run the
# digitisation workflow end to end, and check that the outputs were produced.
set -euo pipefail

# Two jobs merged with hadd, as production inputs are: each restarts its event
# numbers at 0, so this checks that read_sim_file ranks events across jobs.
./build/make_test_input smoke_input_job0.root 5
./build/make_test_input smoke_input_job1.root 5
hadd -f smoke_input.root smoke_input_job0.root smoke_input_job1.root

# Remove outputs from previous runs so stale files cannot pass the checks.
rm -f smoke_digi_output.root smoke_digi_validation.root

phlex -c workflows/smoke.jsonnet

for f in smoke_digi_output.root smoke_digi_validation.root; do
    if ! [ -s "$f" ]; then
        echo "missing output: $f" >&2
        exit 1
    fi
done
python scripts/validate_smoke.py smoke_digi_output.root smoke_digi_validation.root
echo "Smoke test OK"
