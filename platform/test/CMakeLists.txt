snd_add_test(platform_test
  SOURCES platform_smoke_test.cpp
  LINK sonus_platform sonus_mocks)

# clock, threads, semaphore, FTZ/DAZ, CPU features, timer output device (base/platform/jobs team)
snd_add_test(platform_runtime_test
  SOURCES platform_runtime_test.cpp
  LINK sonus_platform sonus_mocks)
snd_add_header_checks(platform_header_check
  HEADERS
    snd/platform/clock.hpp snd/platform/thread.hpp snd/platform/semaphore.hpp
    snd/platform/cpu.hpp snd/platform/output_device.hpp snd/platform/platform_module.hpp
    snd/platform/platform_output_device.hpp snd/platform/timer_output_device.hpp
    snd/platform/manual_output_device.hpp snd/platform/web_audio.hpp
    snd/platform/device_enum.hpp snd/platform/workgroup.hpp snd/platform/output_ring.hpp
    snd/platform/load_monitor.hpp snd/platform/driver_core.hpp snd/platform/audio_driver.hpp
    snd/platform/device_info.hpp
  LINK sonus_platform)

# --- Stage 2: output backends and the audio-thread driver (CONTRACTS.md D-61..D-66) ---------
# OS-independent backend decisions (src/common): tested on every OS.
snd_add_test(platform_stream_policy_test SOURCES stream_policy_test.cpp LINK sonus_platform)
target_include_directories(platform_stream_policy_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
snd_add_test(platform_driver_core_test SOURCES driver_core_test.cpp LINK sonus_platform)
snd_add_test(platform_audio_driver_test SOURCES audio_driver_test.cpp LINK sonus_platform sonus_mocks)
# Device kind / transport / layout tables and the name sanitiser (D-225, D-226, D-241..D-244): pure, every OS.
snd_add_test(platform_device_kind_test SOURCES device_kind_test.cpp LINK sonus_platform)
target_include_directories(platform_device_kind_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
# PlatformOutputDevice::PublishDeviceInfo / CurrentDeviceInfo (seam S2); its race test is for [tsan].
snd_add_test(platform_device_info_publish_test SOURCES device_info_publish_test.cpp LINK sonus_platform)
# The manual silent device (D-102).
snd_add_test(platform_manual_device_test SOURCES manual_device_test.cpp LINK sonus_platform)
# The Web Audio backend's native side (D-220): absent, and the unlock helper a no-op.
snd_add_test(platform_web_audio_backend_test SOURCES web_audio_backend_test.cpp LINK sonus_platform)

# ALSA without a sound card (private null / file PCMs). Own main(): exit 77 = SKIP.
if(SND_PLATFORM_ALSA_ENABLED)
  add_executable(platform_alsa_test alsa_device_test.cpp alsa_test_main.cpp)
  snd_apply_options(platform_alsa_test)
  target_link_libraries(platform_alsa_test PRIVATE sonus_testkit sonus_testkit_rthooks sonus_platform)
  target_include_directories(platform_alsa_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
  add_test(NAME platform_alsa_test COMMAND platform_alsa_test)
  set_tests_properties(platform_alsa_test PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
endif()

# Real devices (WASAPI / Core Audio, and ALSA "default" on Linux): built on
# every OS but plays sound only when SND_DEVICE_TEST=1 is set; otherwise it
# exits with 77 (SKIP). See README "出力デバイスの確認".
add_executable(platform_device_play_test device_play_test.cpp device_play_main.cpp)
snd_apply_options(platform_device_play_test)
target_link_libraries(platform_device_play_test PRIVATE sonus_testkit sonus_testkit_rthooks sonus_platform)
add_test(NAME platform_device_play_test COMMAND platform_device_play_test)
set_tests_properties(platform_device_play_test PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set_target_properties(platform_device_play_test PROPERTIES MACOSX_BUNDLE TRUE)
endif()

# --- Independent (adversarial) tests ------------------------------------------------------
snd_add_test(platform_adv_test SOURCES adv_platform_test.cpp LINK sonus_platform sonus_mocks)
# Reproduces a defect (fails until fixed): deadline arithmetic of the timer device wraps.
snd_add_test(platform_defect_timer_test SOURCES defect_timer_test.cpp LINK sonus_platform sonus_mocks)

# SIMD abstraction (dsp team): every compiled path against the scalar path.
# Compiler flags for the AVX2 + FMA kernels of the SIMD tests.
if(MSVC)
  set(_snd_avx2_options /arch:AVX2)
else()
  set(_snd_avx2_options -mavx2 -mfma)
endif()
snd_add_test(platform_simd_test
  SOURCES simd_test.cpp simd_kernels_scalar.cpp simd_kernels_native.cpp
  LINK sonus_platform)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
  target_sources(platform_simd_test PRIVATE simd_kernels_avx2.cpp)
  set_source_files_properties(simd_kernels_avx2.cpp PROPERTIES COMPILE_OPTIONS "${_snd_avx2_options}")
  target_compile_definitions(platform_simd_test PRIVATE SND_SIMD_TEST_HAVE_AVX2=1)
endif()

# Independent SIMD tests: every path against plain C++ references.
snd_add_test(platform_simd_indep_test
  SOURCES simd_indep_test.cpp simd_indep_scalar.cpp simd_indep_native.cpp
  LINK sonus_platform)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
  target_sources(platform_simd_indep_test PRIVATE simd_indep_avx2.cpp)
  set_source_files_properties(simd_indep_avx2.cpp PROPERTIES COMPILE_OPTIONS "${_snd_avx2_options}")
  target_compile_definitions(platform_simd_indep_test PRIVATE SND_SIMD_TEST_HAVE_AVX2=1)
endif()

# --- Independent tests of stage 2 (output backends and the driver, D-61..D-66) -------------
snd_add_test(platform_indep_driver_core_test SOURCES indep_driver_core_test.cpp LINK sonus_platform)
snd_add_test(platform_indep_audio_driver_test SOURCES indep_audio_driver_test.cpp LINK sonus_platform)
snd_add_test(platform_indep_sample_format_test SOURCES indep_sample_format_test.cpp LINK sonus_platform)
target_include_directories(platform_indep_sample_format_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
if(SND_PLATFORM_ALSA_ENABLED)
  # Own main(): exit 77 = SKIP when libasound cannot open a private null PCM.
  add_executable(platform_indep_alsa_test indep_alsa_test.cpp)
  snd_apply_options(platform_indep_alsa_test)
  target_link_libraries(platform_indep_alsa_test PRIVATE sonus_testkit sonus_testkit_rthooks sonus_platform)
  add_test(NAME platform_indep_alsa_test COMMAND platform_indep_alsa_test)
  set_tests_properties(platform_indep_alsa_test PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)
endif()
snd_add_test(platform_indep_driver_fix_test SOURCES indep_driver_fix_test.cpp LINK sonus_platform)
snd_add_test(platform_indep_driver_resume_test SOURCES indep_driver_resume_test.cpp LINK sonus_platform)

# --- Independent tests of the device tables, the name sanitiser and the info accessor (D-225, D-226, D-241..D-244) ---
snd_add_test(platform_indep_device_kind_test SOURCES indep_device_kind_test.cpp LINK sonus_platform)
target_include_directories(platform_indep_device_kind_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
snd_add_test(platform_indep_device_name_test SOURCES indep_device_name_test.cpp LINK sonus_platform)
# The ALSA part (private null / file PCMs) is compiled only with the ALSA backend.
snd_add_test(platform_indep_device_info_test SOURCES indep_device_info_test.cpp LINK sonus_platform)
set_tests_properties(platform_indep_device_info_test PROPERTIES TIMEOUT 180)
if(SND_PLATFORM_ALSA_ENABLED)
  target_compile_definitions(platform_indep_device_info_test PRIVATE SND_PLATFORM_HAVE_ALSA=1)
endif()

# --- Pure decisions of the WASAPI / Core Audio / AVAudioSession glue (WP-03): every OS ---
snd_add_test(platform_os_glue_logic_test SOURCES os_glue_logic_test.cpp LINK sonus_platform)
target_include_directories(platform_os_glue_logic_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
# Independent tests of the same decisions, written from the WP-03 brief (not from the implementation).
snd_add_test(platform_indep_os_glue_logic_test SOURCES indep_os_glue_logic_test.cpp LINK sonus_platform)
target_include_directories(platform_indep_os_glue_logic_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
# Independent tests of the WP-03 review fixes (R-1, R-2, the Apple lost state, R-5, windows-1),
# written from the documents and the recorded decisions (not from the implementation).
snd_add_test(platform_indep_os_glue_fix_test SOURCES indep_os_glue_fix_test.cpp LINK sonus_platform)
target_include_directories(platform_indep_os_glue_fix_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
# Independent tests of the fixes after the final review: how iOS resumes after an interruption.
snd_add_test(platform_indep_final_fixes_test SOURCES indep_final_fixes_test.cpp LINK sonus_platform)
target_include_directories(platform_indep_final_fixes_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
