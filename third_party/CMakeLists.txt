# Third-party code (CONTRACTS.md D-56). Only libopus, and only when
# SND_CODEC_OPUS is ON. See third_party/opus.md for the pinned version, the
# files Sonus compiles and the build settings.
#
# The library is built from source with this file (the upstream build system
# is not bundled). Sonus' warning flags and -Werror are NOT applied: this is
# not our code. The sanitizer flags of the configuration are applied so that
# ASan / UBSan / TSan also see what libopus does inside a decoder slot.

if(NOT SND_CODEC_OPUS)
  return()
endif()

set(_opus_dir ${CMAKE_CURRENT_SOURCE_DIR}/opus)
# third_party/opus is a Git submodule pinned to upstream v1.5.2 (third_party/opus.md).
if(NOT EXISTS ${_opus_dir}/opus_sources.mk)
  message(FATAL_ERROR "libopus: ${_opus_dir} is empty. Initialize the submodule "
                      "(update --init third_party/opus) or configure with -DSND_CODEC_OPUS=OFF.")
endif()

# Reads "VAR = \ file \ file ..." lists from the upstream *_sources.mk files
# (the same lists the upstream autotools / CMake / meson builds use).
function(_snd_opus_sources mkfile var out)
  file(READ ${_opus_dir}/${mkfile} _text)
  # The block runs from "VAR =" to the next empty line.
  string(REGEX MATCH "(^|\n)${var} =[^\n]*(\n[^\n]+)*" _block "${_text}")
  if(NOT _block)
    message(FATAL_ERROR "libopus: ${var} not found in ${mkfile}")
  endif()
  string(REGEX REPLACE "(^|\n)${var} =" "" _block "${_block}")
  string(REPLACE "\\" "" _block "${_block}")
  string(REGEX MATCHALL "[A-Za-z0-9_/]+\\.c" _files "${_block}")
  list(TRANSFORM _files PREPEND ${_opus_dir}/)
  set(${out} ${_files} PARENT_SCOPE)
endfunction()

_snd_opus_sources(celt_sources.mk CELT_SOURCES _celt)
_snd_opus_sources(silk_sources.mk SILK_SOURCES _silk)
_snd_opus_sources(silk_sources.mk SILK_SOURCES_FLOAT _silk_float)
_snd_opus_sources(opus_sources.mk OPUS_SOURCES _opus)
_snd_opus_sources(opus_sources.mk OPUS_SOURCES_FLOAT _opus_float)
# Ambisonics (projection, mapping family 2/3) is not used by Sonus.
list(FILTER _opus EXCLUDE REGEX "opus_projection_(en|de)coder\\.c$|mapping_matrix\\.c$")

add_library(sonus_opus STATIC ${_celt} ${_silk} ${_silk_float} ${_opus} ${_opus_float})
add_library(sonus::opus ALIAS sonus_opus)
target_include_directories(sonus_opus
  PUBLIC  ${_opus_dir}/include
  PRIVATE ${_opus_dir} ${_opus_dir}/celt ${_opus_dir}/silk ${_opus_dir}/silk/float)
target_compile_definitions(sonus_opus PRIVATE
  OPUS_BUILD
  ENABLE_HARDENING    # upstream default: cheap internal consistency checks
  HAVE_LRINTF HAVE_LRINT
  PACKAGE_VERSION="1.5.2")
# Scratch arrays live on the stack (no malloc, thread-safe): C99 VLAs, or alloca
# where the compiler has no VLAs (MSVC; upstream's own MSVC build does the same).
if(MSVC)
  target_compile_definitions(sonus_opus PRIVATE USE_ALLOCA)
else()
  target_compile_definitions(sonus_opus PRIVATE VAR_ARRAYS)
endif()
# Floating-point build, portable C: no OPUS_X86_* / OPUS_ARM_* intrinsics and no
# run-time CPU detection (identical results on every x86-64 / ARM64 machine).
# -w: libopus is not held to Sonus' warning policy. -ffp-contract=off: no FMA
# contraction, so encodes are reproducible across -mfma / non-FMA builds.
if(MSVC)
  # A parent may set /W4 etc. for its directory (add_compile_options); cl then warns
  # (D9025) that /w overrides it. Drop plain warning-level flags from this target only.
  get_target_property(_snd_opus_opts sonus_opus COMPILE_OPTIONS)
  if(_snd_opus_opts)
    list(FILTER _snd_opus_opts EXCLUDE REGEX "^[/-](W[0-4]|Wall|WX)$")
    set_target_properties(sonus_opus PROPERTIES COMPILE_OPTIONS "${_snd_opus_opts}")
  endif()
  # /W0 (not /w): the Visual Studio generator maps it to its WarningLevel, so no
  # default level is left to conflict with.
  target_compile_options(sonus_opus PRIVATE /W0 /fp:precise ${SND_SANITIZE_FLAGS})
else()
  target_compile_options(sonus_opus PRIVATE -w -ffp-contract=off ${SND_SANITIZE_FLAGS})
endif()
set_target_properties(sonus_opus PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
