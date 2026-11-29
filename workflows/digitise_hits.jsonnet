// The output module records the job in the file's provenance: the whole
// configuration (run_info) and the input, whose own provenance it copies.
local workflow = {
  stage: 'digitisation',
  driver: {
    cpp: 'generate_layers',
    layers: {
      spill: { parent: 'job', total: 4},
    },
  },

  sources: {
    rntuple_source: {
      cpp: 'read_sim_file',
      input_file:  '../aegir/fixed_target_mt_output.root',
      ntuple_name: 'events',
      layer:       'spill'
     },
  },

  modules: {
     digitise_hits: {
         cpp: 'digitise_hits',
         layer: 'spill',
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
