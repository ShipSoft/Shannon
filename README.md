# Shannon
Shannon is the digitisation package for the SHiP experiment. It turns the
simulated hits written by [aegir](../simulation/index.md) into per-detector
digitised hit collections, which [Trout](../trout/index.md) then reconstructs.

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
[ship-random](../ship-random/index.md), seeded per event, so results are
reproducible regardless of the number of threads.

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
and writes `digitised_hits.root`. Edit the paths for your own files.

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
