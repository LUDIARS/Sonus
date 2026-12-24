# Compiler options shared by every Sonus target.
#
# snd_apply_options(<target>) adds warnings, the exception/RTTI policy,
# sanitizers and the RT-check definition. Applied by snd_add_module(),
# snd_add_test() and the contract checks.

if(MSVC)
  # cl and clang-cl. /utf-8: sources are UTF-8. /permissive-: standard conformance.
  # /Zc:__cplusplus /Zc:preprocessor: standard __cplusplus value and preprocessor.
  # /wd4324: padding from alignas is intended (cache-line separation).
  # /wd4127: "conditional expression is constant". The tests check layout and contract
  # constants at run time on purpose (SND_CHECK(offsetof(...) < n), C's `if` in the C API
  # check); cl of VS 2022 (14.4x) reports those under /W4 and /WX fails the build.
  set(SND_C_WARNINGS   /W4 /utf-8 /wd4324 /wd4127)
  set(SND_CXX_WARNINGS /W4 /utf-8 /wd4324 /wd4127 /permissive- /Zc:__cplusplus)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    # cl only: clang-cl already has a conforming preprocessor and rejects the flag.
    list(APPEND SND_CXX_WARNINGS /Zc:preprocessor)
  endif()
  if(SND_WERROR)
    list(APPEND SND_C_WARNINGS /WX)
    list(APPEND SND_CXX_WARNINGS /WX)
  endif()
else()
  set(SND_C_WARNINGS   -Wall -Wextra -Wpedantic)
  set(SND_CXX_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor
                       -Wcast-align -Woverloaded-virtual)
  if(SND_WERROR)
    list(APPEND SND_C_WARNINGS -Werror)
    list(APPEND SND_CXX_WARNINGS -Werror)
  endif()
endif()

set(SND_SANITIZE_FLAGS "")
if(SND_SANITIZE AND MSVC)
  # MSVC has AddressSanitizer only (no UBSan / TSan).
  if(NOT SND_SANITIZE STREQUAL "address")
    message(FATAL_ERROR "SND_SANITIZE='${SND_SANITIZE}': MSVC supports only 'address'")
  endif()
  set(SND_SANITIZE_FLAGS /fsanitize=address)
  add_compile_definitions(SND_SANITIZER_ACTIVE=1)
elseif(SND_SANITIZE)
  set(SND_SANITIZE_FLAGS "-fsanitize=${SND_SANITIZE}" -fno-omit-frame-pointer)
  if(SND_SANITIZE MATCHES "undefined")
    # vptr checks need RTTI; the library is built without it.
    list(APPEND SND_SANITIZE_FLAGS -fno-sanitize=vptr -fno-sanitize-recover=all)
  endif()
  # Sanitizer runtimes interpose malloc/pthread themselves; the test kit then
  # only uses operator new hooks and explicit SND_RT_NOTE_* hooks.
  add_compile_definitions(SND_SANITIZER_ACTIVE=1)
  add_link_options(${SND_SANITIZE_FLAGS})
  if(SND_SANITIZE MATCHES "thread" AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
     AND NOT APPLE AND NOT ANDROID)
    # Clang links the sanitizer runtime statically by default (not for Apple platforms and
    # Android, and gcc does not either), and its static thread sanitizer runtime
    # defines operator new / operator delete. The test framework replaces them too
    # (tests/framework/src/rt_hooks_new.cpp, the RT allocation checks): duplicate symbols.
    # With the shared runtime the executable's definitions win. The runtime is not in the
    # loader's search path, so its directory, as the compiler reports it, becomes an rpath.
    execute_process(
      COMMAND ${CMAKE_CXX_COMPILER} -print-runtime-dir
      OUTPUT_VARIABLE SND_CLANG_RUNTIME_DIR
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE SND_CLANG_RUNTIME_RESULT)
    if(NOT SND_CLANG_RUNTIME_RESULT EQUAL 0 OR NOT IS_DIRECTORY "${SND_CLANG_RUNTIME_DIR}")
      message(FATAL_ERROR "SND_SANITIZE='${SND_SANITIZE}': no clang runtime directory "
                          "('${SND_CLANG_RUNTIME_DIR}'); install the compiler's runtime package "
                          "(Debian / Ubuntu: libclang-rt-<version>-dev)")
    endif()
    add_link_options(-shared-libsan "LINKER:-rpath,${SND_CLANG_RUNTIME_DIR}")
  endif()
endif()

if(SND_RT_CHECKS)
  add_compile_definitions(SND_RT_CHECKS=1)
else()
  add_compile_definitions(SND_RT_CHECKS=0)
endif()
if(SND_LIVELINK)
  add_compile_definitions(SND_LIVELINK=1)
else()
  add_compile_definitions(SND_LIVELINK=0)
endif()

function(snd_apply_options target)
  # Determinism (design.md 2.5): no implicit FMA contraction by the compiler.
  # Explicit FMA intrinsics (snd/platform/simd.hpp AVX2+FMA / NEON) are unaffected.
  if(MSVC)
    # /fp:precise does not contract into FMA unless /fp:contract is given.
    target_compile_options(${target} PRIVATE /fp:precise)
    # The CRT's *_s suggestions and min/max macros from <windows.h> are not used.
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
  else()
    target_compile_options(${target} PRIVATE -ffp-contract=off)
  endif()
  target_compile_options(${target} PRIVATE
    $<$<COMPILE_LANGUAGE:C>:${SND_C_WARNINGS}>
    $<$<COMPILE_LANGUAGE:CXX>:${SND_CXX_WARNINGS}>
    ${SND_SANITIZE_FLAGS})
  if(SND_NO_EXCEPTIONS)
    if(MSVC)
      # RTTI off. The exception model is left to the build (CMAKE_CXX_FLAGS has /EHsc):
      # overriding it per target makes cl print D9025, which cannot be silenced, and a
      # different _HAS_EXCEPTIONS than the parent breaks the STL's ODR. Sonus code
      # has no throw / try; the GCC and Clang builds (-fno-exceptions) enforce that.
      target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR->)
    else()
      target_compile_options(${target} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>)
    endif()
  endif()
endfunction()
