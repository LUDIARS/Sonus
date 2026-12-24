set(_core_test_link sonus_core sonus_buildtool sonus_bank sonus_dsp sonus_jobs sonus_io sonus_codec sonus_mocks)

snd_add_test(core_test
  SOURCES core_smoke_test.cpp core_basic_test.cpp core_mix_test.cpp core_voice_test.cpp core_system_test.cpp core_music_test.cpp
  LINK ${_core_test_link})

# Parallel rendering and late chunks (D-43). Repeat under TSan / Release:
#   ctest --repeat until-fail:20 -R core_parallel_test
snd_add_test(core_parallel_test SOURCES core_parallel_test.cpp LINK ${_core_test_link})
set_tests_properties(core_parallel_test PROPERTIES TIMEOUT 300)

# Load: 128 real voices < 30 % of the block (enforced in Release), 4x the limit.
snd_add_test(core_load_test SOURCES core_load_test.cpp LINK ${_core_test_link})
set_tests_properties(core_load_test PROPERTIES TIMEOUT 300)

# Independent tests (stage 2 independent tester): own source kind, analytic checks.
snd_add_test(indep_core_cmd_test SOURCES indep_core_cmd_test.cpp LINK ${_core_test_link})
snd_add_test(indep_core_mix_test SOURCES indep_core_mix_test.cpp LINK ${_core_test_link})
snd_add_test(indep_core_parallel_test SOURCES indep_core_parallel_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_parallel_test PROPERTIES TIMEOUT 300)
snd_add_test(indep_core_bank_test SOURCES indep_core_bank_test.cpp LINK ${_core_test_link})
snd_add_test(indep_core_fixcheck_test SOURCES indep_core_fixcheck_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_fixcheck_test PROPERTIES TIMEOUT 300)
snd_add_test(indep_core_fix2check_test SOURCES indep_core_fix2check_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_fix2check_test PROPERTIES TIMEOUT 600)
snd_add_test(indep_core_load_test SOURCES indep_core_load_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_load_test PROPERTIES TIMEOUT 600)
# Defects the independent tester found in stage 2, now fixed: one executable
# each (the source selects its test with SND_INDEP_FIXED_<key>). Names are the
# former Defect_* names without the prefix (they name the defect they guard).
function(snd_indep_core_fixed name key)
  snd_add_test(${name} SOURCES indep_core_fixed_test.cpp LINK ${_core_test_link})
  target_compile_definitions(${name} PRIVATE SND_INDEP_FIXED_${key}=1)
endfunction()
snd_indep_core_fixed(core_record_order_reserve_before_normal record_order)
snd_indep_core_fixed(core_unregister_loses_unpublished_commands unregister)
snd_indep_core_fixed(core_timed_stop_fades_before_its_clock timed_stop)
snd_indep_core_fixed(core_epoch_ignores_untracked_jobs epoch_untracked)
snd_indep_core_fixed(core_control_on_held_voice control_held)
snd_indep_core_fixed(core_language_switch_back_while_old_bank_unloading language_back)
snd_indep_core_fixed(core_scheduled_start_in_apply_block_never_starts start_in_apply_block)
# Defects found re-checking the stage-2 fixes, now fixed (a3dfbb6): one
# executable each; names are the former Defect_* names without the prefix.
function(snd_indep_core_fixed2 name key)
  snd_add_test(${name} SOURCES indep_core_fixed2_test.cpp LINK ${_core_test_link})
  target_compile_definitions(${name} PRIVATE SND_INDEP_FIXED2_${key}=1)
endfunction()
snd_indep_core_fixed2(core_reregistered_thread_reorders_its_commands reregister)
snd_indep_core_fixed2(core_timed_stop_of_paused_playback_sounds paused_timed_stop)

# Stage 3 group 2: runtime bus-effect parameters, sidechain, voice effects (D-130..D-134).
# Repeat under TSan / Release: ctest --repeat until-fail:20 -R core_fx_test
snd_add_test(core_fx_test SOURCES core_fx_test.cpp LINK ${_core_test_link})
set_tests_properties(core_fx_test PROPERTIES TIMEOUT 600)
snd_add_test(core_fx_kinds_test SOURCES core_fx_kinds_test.cpp LINK ${_core_test_link})
set_tests_properties(core_fx_kinds_test PROPERTIES TIMEOUT 600)
snd_add_test(core_fx_load_test SOURCES core_fx_load_test.cpp LINK ${_core_test_link})
set_tests_properties(core_fx_load_test PROPERTIES TIMEOUT 600)

# Stage 3 group 2, independent tester: D-130 / D-131 / LOD bypass, voice effects D-132..D-134,
# the 14 standard kinds through core. Defect_* tests fail on purpose (see the tester's report).
# Repeat under TSan / Release: ctest --repeat until-fail:20 -R indep_g2_
snd_add_test(indep_g2_fxparam_test SOURCES indep_g2_fxparam_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g2_fxparam_test PROPERTIES TIMEOUT 600)
snd_add_test(indep_g2_voicefx_test SOURCES indep_g2_voicefx_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g2_voicefx_test PROPERTIES TIMEOUT 600)
snd_add_test(indep_g2_kinds_test SOURCES indep_g2_kinds_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g2_kinds_test PROPERTIES TIMEOUT 900)
# snd_config's previous layout through snd_create (api; records the behaviour, see the report).
snd_add_test(indep_g2_config_test SOURCES indep_g2_config_test.cpp LINK sonus)
snd_add_test(indep_g2_impl_test SOURCES indep_g2_impl_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g2_impl_test PROPERTIES TIMEOUT 600)
# Re-check 1 of group 2 (implementation 192bace).
snd_add_test(indep_g2_recheck_test SOURCES indep_g2_recheck_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g2_recheck_test PROPERTIES TIMEOUT 600)
snd_add_test(indep_g2_plugin_budget_test SOURCES indep_g2_plugin_budget_test.cpp LINK ${_core_test_link})

snd_add_test(indep_g3_mix_test SOURCES indep_g3_mix_test.cpp indep_g3_curve_test.cpp LINK ${_core_test_link})
snd_add_test(indep_g3_control_test SOURCES indep_g3_control_test.cpp LINK ${_core_test_link})
snd_add_test(core_g3_mix_test SOURCES core_g3_mix_test.cpp LINK ${_core_test_link})

# The stage-wide script uses area-source, voice-FX, snapshot and spectrum
# interfaces together. Group 3 in isolation has only its own API plus group 2.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/indep_g1_scene.hpp" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/indep_g4_fixture.hpp")
  snd_add_test(indep_b_cross_test SOURCES indep_b_cross_test.cpp indep_g3_spatial_curves_test.cpp LINK ${_core_test_link})
  set_tests_properties(indep_b_cross_test PROPERTIES TIMEOUT 600)
endif()

# Stage 3, session B group 4 (voice management, sequences, notifications, analysis).
snd_add_test(core_g4_test SOURCES core_voice2_test.cpp core_sequence2_test.cpp core_notify2_test.cpp core_analysis_test.cpp
  core_g4_fix1_test.cpp
  LINK ${_core_test_link})
# Determinism (serial / parallel), no allocation, RT safety of the new paths. Repeat under
# TSan / Release: ctest --repeat until-fail:20 -R core_g4_system_test
snd_add_test(core_g4_system_test SOURCES core_g4_system_test.cpp LINK ${_core_test_link})
set_tests_properties(core_g4_system_test PROPERTIES TIMEOUT 300)
# Load: 4x the limit over steal modes; 128 voices with loudness and spectrum (< 30 % in Release).
snd_add_test(core_g4_load_test SOURCES core_g4_load_test.cpp LINK ${_core_test_link})
set_tests_properties(core_g4_load_test PROPERTIES TIMEOUT 600)

# Stage 3 group 4, independent tester (own fixture indep_g4_fixture.hpp). Defect_* tests fail
# on purpose until the implementation is fixed.
snd_add_test(indep_g4_seq_test SOURCES indep_g4_seq_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g4_seq_test PROPERTIES TIMEOUT 600)
snd_add_test(indep_g4_voice_test SOURCES indep_g4_voice_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g4_voice_test PROPERTIES TIMEOUT 600)
snd_add_test(indep_g4_analysis_test SOURCES indep_g4_analysis_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g4_analysis_test PROPERTIES TIMEOUT 600)
snd_add_test(indep_g4_system_test SOURCES indep_g4_system_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_g4_system_test PROPERTIES TIMEOUT 600)
snd_add_test(indep_g4_recheck_test SOURCES indep_g4_recheck_test.cpp LINK ${_core_test_link})
snd_add_test(indep_g4_boundaries_test SOURCES indep_g4_boundaries_test.cpp LINK ${_core_test_link} sonus_music)

snd_add_test(indep_g1_spatial_test SOURCES indep_g1_spatial_test.cpp LINK ${_core_test_link})
snd_add_test(indep_g1_routing_test SOURCES indep_g1_routing_test.cpp LINK ${_core_test_link})
snd_add_test(indep_g1_stop_test SOURCES indep_g1_stop_test.cpp LINK ${_core_test_link})

snd_add_test(core_g1_scene_test SOURCES core_g1_scene_test.cpp LINK ${_core_test_link})

target_sources(indep_g1_routing_test PRIVATE indep_g1_wire_test.cpp)

# Device-adaptive audio (WP-06 step 0): render goldens captured from the core sources of 979a121
# before any binaural / output-profile change; bit-exact in every configuration.
snd_add_test(core_render_baseline_test SOURCES core_render_baseline_test.cpp LINK ${_core_test_link}
  GOLDEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/golden)
# Device-adaptive audio (WP-06): binaural hosting, thinning, kernel cap, virtualiser.
# Repeat under TSan: ctest --repeat until-fail:20 -R core_binaural_test
snd_add_test(core_binaural_test SOURCES core_binaural_test.cpp LINK ${_core_test_link})
set_tests_properties(core_binaural_test PROPERTIES TIMEOUT 600)
# Binaural load: 128 real 3D voices < 30 % of the block (enforced in Release); kernel cap in every build.
snd_add_test(core_binaural_load_test SOURCES core_binaural_load_test.cpp LINK ${_core_test_link})
set_tests_properties(core_binaural_load_test PROPERTIES TIMEOUT 300)
# Device-adaptive audio (WP-06), independent tester: binaural hosting from FINAL.md and the brief.
snd_add_test(indep_core_binaural_test SOURCES indep_core_binaural_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_binaural_test PROPERTIES TIMEOUT 600)
# Repeat under TSan: ctest --repeat until-fail:20 -R indep_core_binaural_mt_test
snd_add_test(indep_core_binaural_mt_test SOURCES indep_core_binaural_mt_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_binaural_mt_test PROPERTIES TIMEOUT 600)
# F-2: snd_get_binaural_info read by other threads gives one block's values (independent; run under TSan too).
snd_add_test(indep_core_binaural_info_test SOURCES indep_core_binaural_info_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_binaural_info_test PROPERTIES TIMEOUT 600)
# Device-adaptive audio (WP-07), independent tester: output profiles (selection oracle, recorded inputs,
# switching, latency policy, replay) and the output stage as a black box, from FINAL.md and the brief.
# Repeat under TSan: ctest --repeat until-fail:20 -R indep_core_output_profile_test
snd_add_test(indep_core_output_profile_test SOURCES indep_core_output_profile_test.cpp LINK ${_core_test_link} sonus_music)
set_tests_properties(indep_core_output_profile_test PROPERTIES TIMEOUT 600)
# Independent tests of bank profile rows (OPRF, bank format 2.2) through core (WP-09, seam S7).
snd_add_test(indep_core_output_profile_bank_test SOURCES indep_core_output_profile_bank_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_output_profile_bank_test PROPERTIES TIMEOUT 600)
# Independent tests of the fixes after the final review: signs of zero, snapshot fades, the published offset.
snd_add_test(indep_core_final_fixes_test SOURCES indep_final_fixes_test.cpp LINK ${_core_test_link})
set_tests_properties(indep_core_final_fixes_test PROPERTIES TIMEOUT 600)
# The output stage as a black box; "off" against WP-06's baseline goldens (read only, compare mode).
snd_add_test(indep_core_output_stage_test SOURCES indep_core_output_stage_test.cpp LINK ${_core_test_link}
  GOLDEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/golden)
set_tests_properties(indep_core_output_stage_test PROPERTIES TIMEOUT 600)
# Device-adaptive audio (WP-07): output profiles. Pure selection model.
snd_add_test(core_output_profile_select_test SOURCES core_output_profile_select_test.cpp LINK ${_core_test_link})
# Output profiles in core: inputs, selection, switching, snapshot layer, latency, live override.
# Repeat under TSan: ctest --repeat until-fail:20 -R core_output_profile_test
snd_add_test(core_output_profile_test SOURCES core_output_profile_test.cpp LINK ${_core_test_link})
set_tests_properties(core_output_profile_test PROPERTIES TIMEOUT 300)
# The runtime-owned output stage; "off" is checked against WP-06's baseline goldens (read only).
snd_add_test(core_output_stage_test SOURCES core_output_stage_test.cpp LINK ${_core_test_link}
  GOLDEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/golden)
set_tests_properties(core_output_stage_test PROPERTIES TIMEOUT 600)
# Output stage load: 128 real voices with the COMPACT_SPEAKER stage < 30 % of the block (enforced in Release).
snd_add_test(core_output_stage_load_test SOURCES core_output_stage_load_test.cpp LINK ${_core_test_link})
set_tests_properties(core_output_stage_load_test PROPERTIES TIMEOUT 300)
# Bank format 2.2 OPRF rows through the core reader (seam S7, WP-09): banks built by the build tool.
snd_add_test(core_output_profile_bank_test SOURCES core_output_profile_bank_test.cpp LINK ${_core_test_link})
