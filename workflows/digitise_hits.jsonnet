// The output module records the job in the file's provenance: the whole
// configuration (run_info) and the input, whose own provenance it copies.
local input_file = '../aegir/fixed_target_mt_output.root';
local ntuple_name = 'events';
local workflow = {
  stage: 'digitisation',
  driver: {
    cpp: 'rntuple_entries_driver',
    input_file: input_file,
    ntuple_name: ntuple_name,
    layer: 'spill',
    // max_events: 100,  // uncomment for a quick partial run
  },

  sources: {
    rntuple_source: {
      cpp: 'read_sim_file',
      input_file:  input_file,
      ntuple_name: ntuple_name,
      layer:       'spill',
      // The simulated PoT sets how much of the spill the events are spread
      // over. It is read from the input's provenance; files written before
      // aegir recorded provenance need it set here.
      // pot: 10000,
      // Set to reproduce the event times of an earlier run; unset, a seed is
      // drawn and logged.
      // time_seed: 42,
     },
  },

  modules: {
     digitise_hits: {
         cpp: 'digitise_hits',
         layer: 'spill',
         // Drop hits outside the spill, e.g. from radioactive decays, which
         // can be hours late. The tolerance is for the time of flight. The
         // simulated truth is still written in full.
         // skip_out_of_spill: true,
         // spill_tolerance_ns: 1000,
     },
    output: {
      cpp: 'digitised_output_module',
      rntuple_file: 'digitised_hits.root',
    },
  },
};

workflow + {
  modules+: {
    output+: {
      run_info: std.manifestJsonMinified(workflow),
      input_files: [workflow.sources.rntuple_source.input_file],
    },
  },
}
