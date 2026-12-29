# Changelog

All notable changes to this project will be documented in this file.

## [0.6.0] - 2026-12-29

### Features

- Add sorted random number generators
- Distribute input events in time
- Read the input's event count from its provenance (#70)
- Record job provenance in the digitised output
- *(digitise_hits)* Add an option to skip hits outside the spill
- [**breaking**] Count hits that cannot be digitised instead of throwing

### Bug fixes

- Use ROOT::RFile with ROOT 6.42
- Keep linked libraries on macOS without --no-as-needed
- *(pixi)* Diff clang-tidy-diff against the merge base
- Rank events across the jobs of a merged input
- Make install-hooks work with prek 0.6
- Check the hooks path and drop old hook registrations
- Require prek 0.6.1, the first with uninstall --scope
- *(driver)* List the job as a layer so folds over the job finish
- Fail the job when the output cannot be written
- Report histogram write errors that occur on close
- Expand file names as ROOT does before comparing or removing them
- Write the histograms when the provenance record fails
- Leave a negative seed out of the provenance record
- *(read_sim_file)* Lower the maximum time cache depth to 20
- *(make_test_input)* Reject negative counts of events and unknown hits
- Let clang-tidy and gcovr count the CPUs

### Refactor

- Apply clang-tidy's mechanical fixes
- Read simulation files directly now that ROOT 6.42 is required
- *(digitise_hits)* Copy the digitised hits
- Move the digitisation into a core library with unit tests
- [**breaking**] Read the event index from the hit handle
- [**breaking**] Write the output from one node at the end of the job

### Documentation

- Drop Geant4 from the dependency list and keywords
- Link documentation site from README
- Describe the pot and time_seed source settings
- Describe the input, options and outputs in the README
- Say how Shannon counts PoT and when event times are ordered

### Testing

- Add Catch2 unit tests
- Match the whole rejected-hit count in unknown_detector.sh

### Miscellaneous

- Enhance README with detailed project information
- Open automated PRs as ship's mate
- Fail pull requests on new clang-tidy findings
- Sync shared configs
- Update pixi lock file
- Move pixi lock updates to Renovate
- Check the aggregator jobs with check-jobs

### Build

- *(pixi)* Add a dev environment
- Relock libjsonnet from conda-forge
- Require LLVM 20 for the clang-tidy-diff task
- Lock ROOT 6.42
- Drop the unused geant4 dependency
- Drop unused pythia8 and geometry service dependencies
- Require data-model 0.7
- Cap phlex below 0.5

## [0.5.0] - 2026-10-20

Digitised output can differ from earlier releases in the last bit: ship-random
0.4 computes the Gaussian smearing with `std::fma`, so the same seed now gives
the same bits on every platform. The time offset is unchanged.

### Build

- Keep ship-random below 0.3
- Move to ship-random 0.4

## [0.4.1] - 2026-10-18

### Bug fixes

- Read simulation files written with data-model 0.5

### Miscellaneous

- Build and test on linux-aarch64

## [0.4.0] - 2026-10-17

### Refactor

- [**breaking**] Move Shannon into the SHiP namespace

### Miscellaneous

- Add advisory builds against ShipSoft library mains

### Build

- Resolve SHiP packages from ship-experiment/stable
## [0.3.0] - 2026-10-14

### Features

- Save a copy of sim hits
- Add version
- Copy sim particles
- Add random time-offset to hits
- [**breaking**] Require phlex 0.4.1

### Bug fixes

- Let a failed git diff fail the clang-tidy-diff task

### Refactor

- Reuse selector identifiers now that phlex no longer moves from them
- Take PhiloxRng from ship-random

### Documentation

- Adopt AI policy
- Describe what the clang-tidy gate actually does, and fix the local check
- *(output)* Drop the selector lvalue-move note

### Miscellaneous

- Update pixi lock file
- Remove redundant PR checklist template
- Grant config-sync job explicit permissions
- Update pixi lock file
- Sync shared configs
- Gate merges on uniform aggregator checks
- Check C++ against the Core Guidelines with clang-tidy
- *(lint)* Move clang-format to 23 and gersemi to 0.29.1
- Update pixi lock file

### Build

- Consume shipdatamodel 0.3.0 and drop the data-model overlay
- Keep shipdatamodel below 0.6
## [0.2.0] - 2026-07-22

### Features

- Write digitised hits and validation histograms in output module
- Add smoke-test workflow

### Bug fixes

- *(output)* Align digitised rntuple names and trim dead includes/config
- Match digitised product suffixes to output tuple order
- Open a separate RNTuple reader per provider
- Emit RUNPATH so the data-model overlay wins at runtime
- Include <type_traits> directly for std::remove_cvref_t
- Reject colliding rntuple and histogram output paths
- Follow data-model rename of DetectorID to detector_id
- Remove stale smoke outputs and validate contents with ROOT
- Reject event counts exceeding the uint32_t event counter

### Refactor

- Make RNTuple field names configurable with defaults
- Delegate detector smearing to a shared gaussian smearer
- Seed a counter-based Philox RNG per event

### Documentation

- Add Doxygen configuration

### Styling

- Apply precommit fixes and sort output

### Build

- Pin data-model overlay install libdir to lib
- Guard CMP0167 setting for CMake versions before 3.30
## [0.1.0] - 2026-07-13

### Features

- Add initial digitisation code

### Bug fixes

- Close namespace and balance braces in digitise_hits
- Add missing include guard in surround_tagger

### Documentation

- Update CONTRIBUTING.md for pixi and prek workflow

### Styling

- Reformat digitise_hits
- Apply clang-format, gersemi and prek fixes

### Miscellaneous

- Initialise repository with README and license
- Rename project from trout to Shannon
- Adopt REUSE license layout
- Add prek hooks and lint environment
- Record formatting commit in git-blame-ignore-revs
- Add GitHub Actions workflows
