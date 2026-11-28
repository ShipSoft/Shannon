#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later

"""Validate the smoke-test outputs of the digitisation workflow.

Checks that the digitised-output file contains all per-detector RNTuples and
that the validation file contains all histograms, each with entries; and that
its provenance records the job and copies the records of the input's jobs as
its ancestors.
"""

import os
import sys

import ROOT

NTUPLES = [
    "calorimeter_hits",
    "sbt_hits",
    "straw_tubes_hits",
    "timing_detector_hits",
    "ubt_hits",
]

HISTOGRAMS = [
    "h_ubt_multiplicity",
    "h_sbt_multiplicity",
    "h_straw_tubes_multiplicity",
    "h_calorimeter_multiplicity",
    "h_timing_detector_multiplicity",
    "h_hit_x",
    "h_hit_y",
    "h_hit_z",
]


def check_ntuples(path):
    errors = []
    for name in NTUPLES:
        try:
            reader = ROOT.RNTupleReader.Open(name, path)
        except Exception as e:
            errors.append(f"{path}: cannot open RNTuple '{name}': {e}")
            continue
        if reader.GetNEntries() == 0:
            errors.append(f"{path}: RNTuple '{name}' has no entries")
    return errors


N_SPILLS = 10  # driver total in workflows/smoke.jsonnet
N_INPUT_JOBS = 2  # make_test_input jobs merged in scripts/smoke.sh
SEED = 42  # digitise_hits seed in workflows/smoke.jsonnet


def check_provenance(path):
    ROOT.gSystem.Load("libSHiPDataModelIO")
    ROOT.gInterpreter.Declare('#include "SHiP/io/Provenance.hpp"')
    provenance = ROOT.SHiP.io.read_provenance(path)
    if provenance.jobs.size() != 1:
        return [f"provenance: expected 1 job record, got {provenance.jobs.size()}"]
    if provenance.ancestors.size() != N_INPUT_JOBS:
        return [
            f"provenance: expected {N_INPUT_JOBS} ancestors, got {provenance.ancestors.size()}"
        ]
    job = provenance.jobs[0]
    errors = []

    def expect(name, got, want):
        if got != want:
            errors.append(f"provenance {name}: got {got!r}, expected {want!r}")

    expect("producer", str(job.producer), "Shannon")
    ancestors = list(provenance.ancestors)
    expect("ancestor producers", {str(a.producer) for a in ancestors}, {"make_test_input"})
    expect(
        "parents",
        sorted(str(u) for u in job.parent_job_uuids),
        sorted(str(a.job_uuid) for a in ancestors),
    )
    expect("input_files", [str(f) for f in job.input_files], ["smoke_input.root"])
    expect("n_events_written", int(job.n_events_written), N_SPILLS)
    expect("pot", job.pot.value() if job.pot.has_value() else None, float(N_SPILLS))
    seed = job.seeds["digitise_hits"] if job.seeds.count("digitise_hits") else None
    expect("seeds[digitise_hits]", seed, SEED)
    if not job.versions.count("shannon"):
        errors.append("provenance versions: no 'shannon'")
    return errors


def check_histograms(path):
    try:
        file = ROOT.TFile.Open(path)
    except OSError as e:
        return [f"{path}: cannot open file: {e}"]
    if not file or file.IsZombie():
        return [f"{path}: cannot open file"]
    errors = []
    for name in HISTOGRAMS:
        hist = file.Get(name)
        if not hist:
            errors.append(f"{path}: missing histogram '{name}'")
        elif hist.GetEntries() == 0:
            errors.append(f"{path}: histogram '{name}' has no entries")
    return errors


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(f"usage: {sys.argv[0]} <digi_output.root> <validation.root>", file=sys.stderr)
        sys.exit(2)
    errors = (
        check_ntuples(sys.argv[1])
        + check_provenance(sys.argv[1])
        + check_histograms(sys.argv[2])
    )
    for error in errors:
        print(error, file=sys.stderr)
    sys.stdout.flush()
    sys.stderr.flush()
    # Skip interpreter shutdown to dodge a PyROOT RNTuple teardown crash.
    os._exit(1 if errors else 0)
