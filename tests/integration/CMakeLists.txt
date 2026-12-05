# Cross-module tests (design.md 14: golden audio, determinism, load/burst,
# feature coverage). They link the full `sonus` library plus the mocks.
snd_add_test(integration_test
  SOURCES integration_smoke_test.cpp
  LINK sonus sonus_mocks)

# Stage 1.5: buildtool <-> codec / dsp / bank (A1-11). Links the modules directly
# (the composition root `sonus` does not contain the build tool).
snd_add_test(integration_build_pipeline_test
  SOURCES build_pipeline_test.cpp
  LINK sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_build_pipeline_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)
target_compile_definitions(integration_build_pipeline_test PRIVATE SND_SPEC_DIR="${PROJECT_SOURCE_DIR}/spec")

# Stage 1.5: end to end (buildtool -> memory FS -> IoScheduler -> BankManager ->
# codec -> dsp resampler -> bus effects), golden + analytic checks.
snd_add_test(integration_end_to_end_test
  SOURCES end_to_end_test.cpp
  LINK sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_end_to_end_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)

# --- Independent tests (contract 1.1 / stage 1.5) ------------------------------------
# buildtool output vs bank-format.md 6.3 / 6.5 with reference code written from the
# spec (PCM bytes, WAV/IMA reference decoder, seek rows, stream files), DSPN vs dsp.
snd_add_test(integration_indep_format11_test
  SOURCES indep_format11_test.cpp
  LINK sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_indep_format11_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)
set_tests_properties(integration_indep_format11_test PROPERTIES TIMEOUT 600)
# Bus effect parameters from the bank are audible (analytic lowpass response, limiter at its ceiling).
snd_add_test(integration_indep_bus_effects11_test
  SOURCES indep_bus_effects11_test.cpp
  LINK sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_indep_bus_effects11_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)
# Re-check of D-54: the runtime's DSP reservation (compute hook, fallback, refusals).
snd_add_test(integration_indep_dsp_reserve11_test
  SOURCES indep_dsp_reserve11_test.cpp
  LINK sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_indep_dsp_reserve11_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)

# Stage 2: end to end through core (project -> bank -> IoScheduler -> core -> output).
snd_add_test(integration_core_end_to_end_test
  SOURCES core_end_to_end_test.cpp
  LINK sonus_core sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_core_end_to_end_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/core/test)

# Opus (D-56..D-60): buildtool -> bank (ParseBank) -> codec, analytic checks; with
# SND_CODEC_OPUS=OFF it checks that the build rejects OPUS assets.
snd_add_test(integration_opus_pipeline_test
  SOURCES opus_pipeline_test.cpp
  LINK sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_opus_pipeline_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)
set_tests_properties(integration_opus_pipeline_test PROPERTIES TIMEOUT 600)

# Stage 2, source: project -> buildtool -> bank + stream file -> IoScheduler -> core
# with the Sample / Stream kinds of the composition root (compose::SourceKinds).
snd_add_test(integration_source_end_to_end_test
  SOURCES source_end_to_end_test.cpp
  LINK sonus sonus_source sonus_core sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_source_end_to_end_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)
set_tests_properties(integration_source_end_to_end_test PROPERTIES TIMEOUT 600)

# Independent tests of the source module through core (indep_*), harness of source/test.
snd_add_test(integration_indep_source_core_test
  SOURCES indep_source_core_test.cpp
  LINK sonus_source sonus_core sonus_buildtool sonus_bank sonus_dsp sonus_jobs sonus_io sonus_codec sonus_mocks)
target_include_directories(integration_indep_source_core_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/source/test)
set_tests_properties(integration_indep_source_core_test PROPERTIES TIMEOUT 900)
snd_add_test(integration_indep_source_reload_test
  SOURCES indep_source_reload_test.cpp
  LINK sonus_source sonus_core sonus_buildtool sonus_bank sonus_dsp sonus_jobs sonus_io sonus_codec sonus_mocks)
target_include_directories(integration_indep_source_reload_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/source/test)
set_tests_properties(integration_indep_source_reload_test PROPERTIES TIMEOUT 1500)
snd_add_test(integration_indep_source_reload2_test
  SOURCES indep_source_reload2_test.cpp
  LINK sonus_source sonus_core sonus_buildtool sonus_bank sonus_dsp sonus_jobs sonus_io sonus_codec sonus_mocks)
target_include_directories(integration_indep_source_reload2_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/source/test)
set_tests_properties(integration_indep_source_reload2_test PROPERTIES TIMEOUT 900)
snd_add_test(integration_indep_io_reopen_test
  SOURCES indep_io_reopen_test.cpp
  LINK sonus_io sonus_base sonus_mocks)
set_tests_properties(integration_indep_io_reopen_test PROPERTIES TIMEOUT 600)
snd_add_test(integration_indep_load_cpu_test
  SOURCES indep_load_cpu_test.cpp
  LINK sonus_source sonus_core sonus_buildtool sonus_bank sonus_dsp sonus_jobs sonus_io sonus_codec sonus_mocks)
target_include_directories(integration_indep_load_cpu_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/source/test)
set_tests_properties(integration_indep_load_cpu_test PROPERTIES TIMEOUT 600)
snd_add_test(integration_indep_source_reload3_test
  SOURCES indep_source_reload3_test.cpp
  LINK sonus_source sonus_core sonus_buildtool sonus_bank sonus_dsp sonus_jobs sonus_io sonus_codec sonus_mocks)
target_include_directories(integration_indep_source_reload3_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/source/test)
set_tests_properties(integration_indep_source_reload3_test PROPERTIES TIMEOUT 900)

# Independent Opus tests: build tool output read with a reader written from
# bank-format.md (§2-§6.5), Opus settings of project-format.md.
snd_add_test(integration_indep_opus_bank_test
  SOURCES indep_opus_bank_test.cpp
  LINK sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs sonus_platform sonus_base sonus_mocks)
target_include_directories(integration_indep_opus_bank_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/codec/test)
set_tests_properties(integration_indep_opus_bank_test PROPERTIES TIMEOUT 600)

# Stage 2: live link (server + client in one process, core underneath). The core
# tests' analytic Sample kind and a dev bank written with the build tool's writer.
set(_ll_link sonus_livelink sonus_core sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs
    sonus_platform sonus_base sonus_mocks)
foreach(_ll livelink_override_test livelink_profiler_test livelink_record_test livelink_tcp_test livelink_stress_test livelink_replay_extremes_test livelink_override_owner_test)
  snd_add_test(integration_${_ll} SOURCES ${_ll}.cpp LINK ${_ll_link})
  target_include_directories(integration_${_ll} PRIVATE ${PROJECT_SOURCE_DIR}/core/test)
  set_tests_properties(integration_${_ll} PROPERTIES TIMEOUT 600)
endforeach()

# Independent live link tests (stage 2 livelink, written from the spec by a separate tester).
foreach(_ll indep_livelink_override_test indep_livelink_protocol_test indep_livelink_profile_record_test indep_livelink_transport_test indep_livelink_replay_fuzz_test indep_livelink_recheck_test indep_livelink_command_check_test indep_livelink_recheck2_test indep_livelink_d87_test indep_livelink_d87b_test indep_livelink_d87c_test)
  snd_add_test(integration_${_ll} SOURCES ${_ll}.cpp LINK ${_ll_link})
  target_include_directories(integration_${_ll} PRIVATE ${PROJECT_SOURCE_DIR}/core/test)
  set_tests_properties(integration_${_ll} PROPERTIES TIMEOUT 600)
endforeach()

# Stage 4: music through core (buildtool -> bank -> core + music system -> output).
# Analytic checks: sample-exact segment boundaries, beat clocks, fade shapes,
# transitions, playlists, stems, stalls, determinism and RT safety.
set(_music_test_link sonus_music sonus_core sonus_buildtool sonus_bank sonus_codec sonus_dsp sonus_io sonus_jobs
    sonus_platform sonus_base sonus_mocks)
function(snd_music_test name)
  snd_add_test(${name} SOURCES ${name}.cpp LINK ${_music_test_link})
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)
  set_tests_properties(${name} PROPERTIES TIMEOUT 600)
endfunction()
snd_music_test(music_segment_test)
snd_music_test(music_transition_test)
snd_music_test(music_transport_test)
snd_music_test(music_system_test)
# Independent music tests (stage 4, written apart from the implementation; properties in
# music_indep_properties.md). Defect_music_* tests fail on purpose until the defect is fixed;
# fixed ones lose the prefix (music_indep_fixed_*).
snd_music_test(music_indep_test)
snd_music_test(music_indep_recheck_test)
snd_music_test(music_indep_recheck2_test)
foreach(n long_stall_beat_early stall_beat_twice state_lost_while_paused seek_before_signature_change samebar_other_signature shuffle_over_32)
  snd_music_test(music_indep_fixed_${n}_test)
endforeach()
function(snd_music_defect name)
  snd_add_test(Defect_music_${name}_test SOURCES defect_music_${name}_test.cpp LINK ${_music_test_link})
  target_include_directories(Defect_music_${name}_test PRIVATE ${PROJECT_SOURCE_DIR}/buildtool/test)
  set_tests_properties(Defect_music_${name}_test PROPERTIES TIMEOUT 600)
endfunction()

# Independent end-to-end test of bank output profiles (WP-09): project -> buildtool -> bank -> public API.
snd_add_test(integration_indep_output_profile_pipeline_test
  SOURCES indep_output_profile_pipeline_test.cpp
  LINK sonus sonus_buildtool sonus_mocks)
set_tests_properties(integration_indep_output_profile_pipeline_test PROPERTIES TIMEOUT 600)

# 1.3 acceptance (WP-12): the central chain with a bank-authored profile through the C API (project built in
# memory -> bank -> snd_create on the mock device -> report -> callback / query -> profile -> captured audio).
# The link line of the api tests (it has the C API and the bank builder together).
snd_add_test(integration_device_profile_acceptance_test
  SOURCES device_profile_acceptance_test.cpp
  LINK sonus sonus_core sonus_music sonus_source sonus_livelink sonus_platform sonus_io sonus_jobs
       sonus_buildtool sonus_codec sonus_mocks)
target_include_directories(integration_device_profile_acceptance_test PRIVATE ${PROJECT_SOURCE_DIR}/api/compose
                           ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/api/test)
set_tests_properties(integration_device_profile_acceptance_test PROPERTIES TIMEOUT 600)

# Independent acceptance tests of WP-12 (one binary per subject), the link line of the acceptance test.
set(_snd_indep_acceptance_tests indep_device_profile_acceptance_chain_test indep_device_profile_acceptance_spatial_test
    indep_device_profile_acceptance_latency_test indep_device_profile_acceptance_compat_test
    indep_device_profile_acceptance_stress_test)
foreach(_t ${_snd_indep_acceptance_tests})
  snd_add_test(integration_${_t}
    SOURCES ${_t}.cpp
    LINK sonus sonus_core sonus_music sonus_source sonus_livelink sonus_platform sonus_io sonus_jobs
         sonus_buildtool sonus_codec sonus_mocks)
  target_include_directories(integration_${_t} PRIVATE ${PROJECT_SOURCE_DIR}/api/compose
                             ${PROJECT_SOURCE_DIR}/buildtool/test ${PROJECT_SOURCE_DIR}/api/test)
  set_tests_properties(integration_${_t} PROPERTIES TIMEOUT 600)
endforeach()
