snd_add_test(api_test
  SOURCES api_smoke_test.cpp
  LINK sonus sonus_mocks)

# Stage 2 api (contract 1.2): the C API end to end through the composition root.
# They link the full `sonus` library; the buildtool (and its test helpers) makes banks.
set(_snd_api_tests api_lifetime_test api_create_test api_entry_rules_test api_synth_test api_device_test api_granular_patch_test api_threads_test
    api_music_test api_end_to_end_test api_host_output_test api_host_fs_test api_playback_gain_test
    api_output_device_test api_device_hook_test api_output_profile_test api_downmix_test
    api_entry_ranges_test api_play_patch_test api_play_modal_test)
foreach(_t ${_snd_api_tests})
  snd_add_test(${_t}
    SOURCES ${_t}.cpp
    LINK sonus sonus_core sonus_music sonus_source sonus_livelink sonus_platform sonus_io sonus_jobs
         sonus_buildtool sonus_codec sonus_mocks)
  target_include_directories(${_t} PRIVATE ${PROJECT_SOURCE_DIR}/api/compose ${PROJECT_SOURCE_DIR}/buildtool/test
                             ${PROJECT_SOURCE_DIR}/tests/integration)
  set_tests_properties(${_t} PROPERTIES TIMEOUT 600)
endforeach()
# 1.3 (WP-08): banks from the core tests' writer; the downmix matrix from dsp.
target_include_directories(api_output_profile_test PRIVATE ${PROJECT_SOURCE_DIR}/core/test)
target_include_directories(api_downmix_test PRIVATE ${PROJECT_SOURCE_DIR}/core/test)
target_link_libraries(api_downmix_test PRIVATE sonus_dsp)

# A missing symlink privilege must not skip the non-link root checks.
snd_add_test(api_host_fs_symlink_test
  SOURCES api_host_fs_test.cpp
  LINK sonus sonus_core sonus_music sonus_source sonus_livelink sonus_platform sonus_io sonus_jobs
       sonus_buildtool sonus_codec sonus_mocks)
target_include_directories(api_host_fs_symlink_test PRIVATE ${PROJECT_SOURCE_DIR}/api/compose
                           ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/tests/integration)
target_compile_definitions(api_host_fs_symlink_test PRIVATE SND_HOST_FS_LINK_TEST=1)
set_tests_properties(api_host_fs_symlink_test PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77)

# Independent tests of the api stage (spec/handoff/README.md 3).
set(_snd_api_indep_tests indep_create_test indep_entry_test indep_synth_test indep_device_test indep_runtime_test
    indep_music_test indep_fix_test indep_host_output_test indep_host_fs_test indep_playback_gain_test
    indep_host_fix_test indep_config13_test indep_output_device_test indep_output_profile_test indep_downmix_test
    indep_output_profile_bank_test)
foreach(_t ${_snd_api_indep_tests})
  snd_add_test(api_${_t}
    SOURCES ${_t}.cpp
    LINK sonus sonus_core sonus_music sonus_source sonus_livelink sonus_platform sonus_io sonus_jobs
         sonus_buildtool sonus_codec sonus_mocks)
  target_include_directories(api_${_t} PRIVATE ${PROJECT_SOURCE_DIR}/api/compose ${PROJECT_SOURCE_DIR}/buildtool/test
                             ${PROJECT_SOURCE_DIR}/tests/integration)
  set_tests_properties(api_${_t} PROPERTIES TIMEOUT 600)
endforeach()
# 1.3 (WP-08 independent tests): the downmix matrix from dsp.
target_link_libraries(api_indep_downmix_test PRIVATE sonus_dsp)
