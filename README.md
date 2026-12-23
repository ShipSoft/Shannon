# Shannon

[![DOI](https://zenodo.org/badge/DOI/10.5281/zenodo.25756985.svg)](https://doi.org/10.5281/zenodo.25756985)

Shannon is the digitisation package for the SHiP experiment. It turns the
simulated hits written by [aegir](https://github.com/ShipSoft/aegir) into
per-detector digitised hit collections, which
[Trout](https://github.com/ShipSoft/Trout) then reconstructs.

Repository: [ShipSoft/Shannon](https://github.com/ShipSoft/Shannon)

User documentation: [Shannon page](https://shipsoft.github.io/Documentation/shannon/) of the SHiP software documentation

API reference: [Doxygen](https://shipsoft.github.io/Shannon/)

## How it works

Shannon is a set of [Phlex](https://github.com/Framework-R-D/phlex) plugins
configured with Jsonnet workflows (stage `digitisation`):

| Plugin | Role |
|--------|------|
| `read_sim_file` | Reads the `events` RNTuple from an aegir output file |
| `digitise_hits` | Digitises the simulated hits per detector (upstream tagger, surround tagger, timing detector, straw tubes, calorimeter) |
| `digitised_output_module` | Writes one RNTuple per detector hit collection into a single ROOT file, plus validation histograms that are written once the last event has been processed |

Hit smearing uses a counter-based Philox generator from
[ship-random](https://github.com/ShipSoft/ship-random), seeded per event, so
results are reproducible regardless of the number of threads.

## Input

An aegir output file: an RNTuple (usually `events`) with a
`std::vector<SHiP::SimHit>` field `sim_hits` and a
`std::vector<SHiP::SimParticle>` field `sim_particles`. Each entry is one
simulated event. Shannon spreads the events over a spill of 1.2 s, using the
number of protons on target (PoT) they represent: a sample of 4e13 PoT, the
nominal spill, fills the whole spill. Unless the `pot` option is set, Shannon
counts each event the simulation processed as one proton on target, taking
the number from the file's provenance record, which aegir writes. Set `pot`
for particle-gun and other samples whose events are not one proton each, and
for older files without provenance.

## Running

After `pixi run build` (see below), inside `pixi shell` or with `pixi run`:

```bash
phlex -c workflows/digitise_hits.jsonnet
```

A simulated hit that can't be digitised (its detector id has no digitiser) is
left out of the output and counted. `digitise_hits` publishes the counts per
event as the `diagnostics` product, sums them over the job, and fails the job
at the end if any hit was left out. Set `on_error: 'warn'` on the module to
log a warning instead.

The digitisation itself is a set of free functions in
`include/SHiP/shannon/` (`digitise_event` and the per-detector models), built
as the static library `shannon_core`. They don't depend on Phlex and are
unit-tested with Catch2 in `tests/`. The plugins read the configuration and
register them.

`workflows/digitise_hits.jsonnet` reads `../aegir/fixed_target_mt_output.root`
and writes `digitised_hits.root`. Edit the paths for your own files. The
activation script puts the plugins on `PHLEX_PLUGIN_PATH`.

## Configuration

`rntuple_entries_driver` makes one `spill` data cell per entry of the input:

| Option | Default | Meaning |
|--------|---------|---------|
| `input_file` | required | The aegir output file |
| `ntuple_name` | required | The RNTuple in it, usually `events` |
| `layer` | `spill` | Name of the data layer |
| `max_events` | all | Process only the first entries |

`read_sim_file` (source):

| Option | Default | Meaning |
|--------|---------|---------|
| `input_file`, `ntuple_name`, `layer` | required | As for the driver |
| `hits_field` | `sim_hits` | Field with the simulated hits |
| `particles_field` | `sim_particles` | Field with the simulated particles |
| `pot` | events processed, from the provenance | Simulated PoT. Required for files without provenance; set it for particle-gun and other samples whose events are not one proton each. If the provenance is present too, this one sets the time window and a warning is logged |
| `time_seed` | drawn and logged | Seed for the event times. Set it to reproduce a run |
| `time_generator` | `approximate` | How the event times are drawn: `approximate` (beta-distributed order statistics, roughly in order of event number; neighbouring events can swap) or `exact` (strictly in order). Files without an `event_number` field get uniform random times, and this option is not used |
| `time_cache_depth`, `max_group_size` | `10`, `1000` | Tuning of the `exact` generator; leave them unless you know why |

`digitise_hits` (transform):

| Option | Default | Meaning |
|--------|---------|---------|
| `layer` | required | Data layer to digitise |
| `seed` | `0` | Seed of the smearing |
| `skip_out_of_spill` | `false` | Drop hits outside the spill, e.g. from radioactive decays hours later. The simulated truth is still written in full |
| `spill_tolerance_ns` | `1000` | With `skip_out_of_spill`, how far past the spill a hit may be, for the time of flight |

`digitised_output_module` (observer):

| Option | Default | Meaning |
|--------|---------|---------|
| `rntuple_file` | `digitised_hits.root` | Output file |
| `histo_file` | `digi_validation.root` | Validation histograms |
| `mode` | `digi` | `noop` runs the chain without writing |
| `layer` | `spill` | Data layer to write |
| `run_info`, `input_files`, `pot`, `external_files` | empty | Recorded in the output's provenance; `workflows/digitise_hits.jsonnet` fills `run_info` and `input_files` |

## Output

`rntuple_file` holds one RNTuple per collection, one entry per hit, with the
hit in a field called `hit`:

| RNTuple | Hit type |
|---------|----------|
| `ubt_hits` | `SHiP::UBTHit` |
| `sbt_hits` | `SHiP::SBTHit` |
| `straw_tubes_hits` | `SHiP::StrawTubesHit` |
| `timing_detector_hits` | `SHiP::TimeDetHit` |
| `calorimeter_hits` | `SHiP::CaloHit` |
| `sim_hits` | `SHiP::SimHit`, the simulated truth |
| `sim_particles` | `SHiP::SimParticle`, the simulated truth |

The file also holds the job's provenance record next to that of the input.

## Building

```bash
git clone https://github.com/ShipSoft/Shannon.git
cd Shannon
pixi run build
pixi run test
pixi run smoke     # generate a small input, run workflows/smoke.jsonnet, check the outputs
```

Other tasks: `configure`, `install`, `clean`, and `clang-tidy` /
`clang-tidy-diff` for static analysis. Shannon is also packaged as `shannon`
on the [prefix.dev/ship-experiment/stable](https://prefix.dev/channels/@ship-experiment/stable) channel.
