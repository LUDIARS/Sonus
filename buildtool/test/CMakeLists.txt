snd_add_test(buildtool_test
  SOURCES buildtool_smoke_test.cpp buildtool_test.cpp
  LINK sonus_buildtool sonus_mocks)
target_compile_definitions(buildtool_test PRIVATE
  SND_BUILDTOOL_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

# Self-check of written banks: the same corruption cases as the runtime's
# ParseBank (bank/test/corruption_cases.hpp, built from bank/test fixtures).
snd_add_test(buildtool_self_check_test
  SOURCES self_check_test.cpp ${PROJECT_SOURCE_DIR}/bank/test/fixture_bank.cpp
  LINK sonus_buildtool sonus_mocks)
target_include_directories(buildtool_self_check_test PRIVATE
  ${PROJECT_SOURCE_DIR}/bank/test ${PROJECT_SOURCE_DIR}/buildtool/src)

# D-104: names hashing to the runtime's reserved ids.
snd_add_test(buildtool_reserved_id_test
  SOURCES reserved_id_test.cpp
  LINK sonus_buildtool sonus_mocks)

# --- Independent tests (test owner, not the implementer) -----------------------------
# JSON (RFC 8259) and WAV readers: boundaries, error positions, fixed-seed fuzz.
# Tests named Defect_* fail on purpose (see the file).
snd_add_test(buildtool_json_wav_edge_test
  SOURCES json_wav_edge_test.cpp
  LINK sonus_buildtool sonus_mocks)

# Portable model/format checks stay available on Windows; OS-specific cases
# are compiled separately so a POSIX header cannot suppress the portable suite.
snd_add_test(buildtool_build_edge_test
  SOURCES build_edge_test.cpp
  LINK sonus_buildtool sonus_mocks)
set_tests_properties(buildtool_build_edge_test PROPERTIES TIMEOUT 600)

if(UNIX AND NOT CMAKE_CROSSCOMPILING)
  snd_add_test(buildtool_build_edge_posix_test
    SOURCES build_edge_test.cpp LINK sonus_buildtool sonus_mocks)
  target_include_directories(buildtool_build_edge_posix_test PRIVATE ${PROJECT_SOURCE_DIR}/tests/posix)
  target_compile_definitions(buildtool_build_edge_posix_test PRIVATE SND_TEST_POSIX_CASES=1
    SND_TEST_CXX="${CMAKE_CXX_COMPILER}"
    SND_TEST_PUBLIC_INCLUDE="${PROJECT_SOURCE_DIR}/contract/public/include"
    SND_BUILD_EXE="$<TARGET_FILE:sonus-build>")
  add_dependencies(buildtool_build_edge_posix_test sonus-build)
  set_tests_properties(buildtool_build_edge_posix_test PROPERTIES TIMEOUT 600)
  foreach(_kind build json)
    if(_kind STREQUAL "build")
      set(_source build_edge_test.cpp)
    else()
      set(_source json_wav_edge_test.cpp)
    endif()
    set(_target buildtool_${_kind}_locale_posix_test)
    snd_add_test(${_target} SOURCES ${_source} LINK sonus_buildtool sonus_mocks)
    target_include_directories(${_target} PRIVATE ${PROJECT_SOURCE_DIR}/tests/posix)
    target_compile_definitions(${_target} PRIVATE SND_TEST_LOCALE_CASES=1)
    set_tests_properties(${_target} PROPERTIES TIMEOUT 600)
  endforeach()
endif()

# In-memory project / output (ProjectSource, memoryOutput) and patches (patch.hpp).
snd_add_test(buildtool_source_patch_test
  SOURCES source_patch_test.cpp
  LINK sonus_buildtool sonus_mocks)

# Independent tests of group M (tool/test/indep_s7_model_properties.md, G1..G5): patch
# compilation order, invalid graphs and the provisional XPCH chunk.
snd_add_test(buildtool_indep_s7_patch_test
  SOURCES indep_s7_patch_test.cpp
  LINK sonus_buildtool sonus_mocks)

# Defects found by those tests: they fail on purpose, one CTest test each.
snd_add_test(buildtool_indep_s7_defects_test
  SOURCES indep_s7_defects_test.cpp
  LINK sonus_buildtool sonus_mocks)
set_tests_properties(buildtool_indep_s7_defects_test PROPERTIES DISABLED TRUE)  # run per defect below
foreach(_d Defect_ReadPatchChunkAcceptsOutOfRangeIndices)
  add_test(NAME buildtool_indep_s7_${_d} COMMAND buildtool_indep_s7_defects_test --filter ${_d})
  snd_tests_follow_posix_stub(buildtool_indep_s7_defects_test RUNS buildtool_indep_s7_${_d})
endforeach()

# Re-check after D-180c: mutation fuzz of XPCH (consistency of what the reader accepts).
snd_add_test(buildtool_indep_s7_recheck_test
  SOURCES indep_s7_recheck_test.cpp
  LINK sonus_buildtool sonus_mocks)

# Bank format 2.2 (D-233 / D-234): project kind outputProfile -> OPRF, read back by ParseBank.
snd_add_test(buildtool_output_profile_test
  SOURCES output_profile_build_test.cpp
  LINK sonus_buildtool sonus_bank sonus_mocks)
target_compile_definitions(buildtool_output_profile_test PRIVATE
  SND_BUILDTOOL_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data"
  SND_OP_TYPES_H="${PROJECT_SOURCE_DIR}/contract/public/include/snd/types.h")

# WP-09 independent tests: project kind outputProfile -> OPRF (project-format.md, bank-format.md §6).
snd_add_test(buildtool_indep_output_profile_test
  SOURCES indep_output_profile_test.cpp
  LINK sonus_buildtool sonus_bank sonus_mocks)
set_tests_properties(buildtool_indep_output_profile_test PROPERTIES TIMEOUT 600)

# Inline Patch programs with the contract 1.4 nodes (D-246, D-247, D-249).
snd_add_test(buildtool_patch_inline_test
  SOURCES patch_inline_test.cpp
  LINK sonus_buildtool sonus_mocks)
target_include_directories(buildtool_patch_inline_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

# The waveform / synth data size of each built bank (D-250).
snd_add_test(buildtool_data_size_test
  SOURCES data_size_test.cpp
  LINK sonus_buildtool sonus_mocks)

# Modal synths and the analysis for resynthesis (D-251, D-252).
snd_add_test(buildtool_modal_analysis_test
  SOURCES modal_analysis_test.cpp
  LINK sonus_buildtool sonus_mocks)
target_include_directories(buildtool_modal_analysis_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
