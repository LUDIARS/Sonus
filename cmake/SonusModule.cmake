# Helpers for module, test and header-check targets.
#
# Module layout (every module directory under the repository root):
#   <module>/CMakeLists.txt          calls snd_add_module(<module> SOURCES ...)
#   <module>/include/snd/<module>/   headers other modules may include
#   <module>/src/                    private implementation
#   <module>/test/CMakeLists.txt     calls snd_add_test(...)
#
# Dependencies come from SND_MODULE_DEPS_<module> in the root CMakeLists.txt
# (design.md 12.1). They are linked PRIVATE except for the foundation modules
# `base` and `platform`, which propagate (everyone needs handles, SPSC, SIMD).
# Consequence: a module's public headers may only expose types from the
# contract, base and platform. Anything else is an implementation detail.

set(SND_FOUNDATION_MODULES base platform)

function(snd_add_module name)
  cmake_parse_arguments(M "HEADER_ONLY" "" "SOURCES" ${ARGN})
  set(target sonus_${name})
  if(NOT DEFINED SND_MODULE_DEPS_${name})
    message(FATAL_ERROR "Module '${name}' is not in the 12.1 dependency table (root CMakeLists.txt)")
  endif()

  add_library(${target} STATIC ${M_SOURCES})
  add_library(sonus::${name} ALIAS ${target})
  target_include_directories(${target}
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  snd_apply_options(${target})

  if(DEFINED SND_MODULE_CONTRACT_${name} AND SND_MODULE_CONTRACT_${name} STREQUAL "public")
    target_link_libraries(${target} PUBLIC sonus_contract_public)
  else()
    target_link_libraries(${target} PUBLIC sonus_contract)
  endif()

  foreach(dep IN LISTS SND_MODULE_DEPS_${name})
    if(dep IN_LIST SND_FOUNDATION_MODULES)
      target_link_libraries(${target} PUBLIC sonus_${dep})
    else()
      target_link_libraries(${target} PRIVATE sonus_${dep})
    endif()
  endforeach()

  set_property(GLOBAL APPEND PROPERTY SND_ALL_MODULES ${name})

  if(SND_BUILD_TESTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/CMakeLists.txt)
    add_subdirectory(test)
  endif()
endfunction()

# snd_add_test(<name> SOURCES <files...> [LINK <targets...>] [GOLDEN_DIR <dir>] [NO_RT_HOOKS])
# Builds one test executable using the in-repo runner and registers it with CTest.
# GOLDEN_DIR: directory holding reference audio (*.sndg) for snd::test::CompareGolden().
# Headers that exist only on POSIX systems. A test whose sources (or the local
# headers they include) use one of them is not built on Windows; the skipped
# tests are listed by snd_report_skipped_tests() at the end of the configure.
set(SND_POSIX_ONLY_INCLUDE_RE
    "#[ \t]*include[ \t]*<(unistd|pthread|dlfcn|poll|sched|spawn|sys/(wait|resource|mman|time|socket|ioctl|un|select|syscall))\\.h>")

# Sets <out> to the first POSIX-only file reached from <file> (quoted includes
# are followed inside the source tree), or to "" when there is none.
function(_snd_find_posix_only out file)
  set(pending "${file}")
  set(seen "")
  set(found "")
  while(pending AND NOT found)
    list(POP_FRONT pending f)
    if(f IN_LIST seen OR NOT EXISTS "${f}")
      continue()
    endif()
    list(APPEND seen "${f}")
    file(READ "${f}" text)
    # A file marked "sonus: posix-includes-guarded" keeps its POSIX headers behind #if.
    if(text MATCHES "${SND_POSIX_ONLY_INCLUDE_RE}" AND NOT text MATCHES "sonus: posix-includes-guarded")
      set(found "${f}")
      break()
    endif()
    get_filename_component(dir "${f}" DIRECTORY)
    string(REGEX MATCHALL "#[ \t]*include[ \t]*\"[^\"]+\"" incs "${text}")
    foreach(inc IN LISTS incs)
      string(REGEX REPLACE ".*\"([^\"]+)\".*" "\\1" rel "${inc}")
      foreach(base IN ITEMS "${dir}" "${PROJECT_SOURCE_DIR}")
        if(EXISTS "${base}/${rel}")
          list(APPEND pending "${base}/${rel}")
          break()
        endif()
      endforeach()
    endforeach()
  endwhile()
  set(${out} "${found}" PARENT_SCOPE)
endfunction()

# snd_tests_follow_posix_stub(<target> [RUNS <tests...>] [NEEDS <tests...>])
# For tests registered by hand around a snd_add_test target that became a POSIX-only
# stub on this platform: RUNS tests run the stub itself (reported as skipped, exit 77),
# NEEDS tests use what the real target would have produced (disabled).
function(snd_tests_follow_posix_stub target)
  cmake_parse_arguments(F "" "" "RUNS;NEEDS" ${ARGN})
  get_target_property(stub ${target} SND_POSIX_ONLY_STUB)
  if(NOT stub)
    return()
  endif()
  if(F_RUNS)
    set_tests_properties(${F_RUNS} PROPERTIES SKIP_RETURN_CODE 77)
  endif()
  if(F_NEEDS)
    set_tests_properties(${F_NEEDS} PROPERTIES DISABLED TRUE)
  endif()
endfunction()

function(snd_report_skipped_tests)
  get_property(skipped GLOBAL PROPERTY SND_SKIPPED_TESTS)
  if(skipped)
    list(LENGTH skipped n)
    message(STATUS "Sonus: ${n} POSIX-only tests are not built on this platform:")
    foreach(s IN LISTS skipped)
      message(STATUS "  ${s}")
    endforeach()
  endif()
endfunction()

function(snd_add_test name)
  cmake_parse_arguments(T "NO_RT_HOOKS" "GOLDEN_DIR" "SOURCES;LINK" ${ARGN})
  if(WIN32)
    # Drop the POSIX-only sources (their SND_TESTs are not registered). A test left
    # without sources becomes a stub that CTest reports as skipped, so callers can
    # still set properties on it.
    set(kept "")
    foreach(src IN LISTS T_SOURCES)
      get_filename_component(abs "${src}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
      _snd_find_posix_only(posix "${abs}")
      if(posix)
        file(RELATIVE_PATH rel "${PROJECT_SOURCE_DIR}" "${posix}")
        file(RELATIVE_PATH srel "${PROJECT_SOURCE_DIR}" "${abs}")
        set_property(GLOBAL APPEND PROPERTY SND_SKIPPED_TESTS "${name}: ${srel} (${rel})")
      else()
        list(APPEND kept "${src}")
      endif()
    endforeach()
    if(NOT kept)
      set(stub "${CMAKE_CURRENT_BINARY_DIR}/${name}_posix_only_stub.cpp")
      file(CONFIGURE OUTPUT "${stub}" CONTENT
           "#include <cstdio>\nint main() { std::puts(\"${name}: POSIX-only, skipped\"); return 77; }\n")
      add_executable(${name} "${stub}")
      set_target_properties(${name} PROPERTIES SND_POSIX_ONLY_STUB TRUE)
      add_test(NAME ${name} COMMAND ${name})
      set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
      return()
    endif()
    set(T_SOURCES ${kept})
  endif()
  add_executable(${name} ${T_SOURCES})
  snd_apply_options(${name})
  if(MSVC)
    # Test data mixes int / double literals with float members ({0, 0.8f}, sin() * 0.5f);
    # MSVC's C4244 / C4267 flag those in std::pair / tuple constructors. Library code
    # keeps the full warning set.
    target_compile_options(${name} PRIVATE /wd4244 /wd4267)
  endif()
  target_link_libraries(${name} PRIVATE sonus_testkit_main sonus_testkit ${T_LINK})
  if(NOT T_NO_RT_HOOKS)
    target_link_libraries(${name} PRIVATE sonus_testkit_rthooks)
  endif()
  if(T_GOLDEN_DIR)
    target_compile_definitions(${name} PRIVATE SND_GOLDEN_DIR="${T_GOLDEN_DIR}")
  else()
    target_compile_definitions(${name} PRIVATE SND_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
  endif()
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 120)
endfunction()

# snd_add_header_checks(<target> BASE_DIR <dir> HEADERS <relative paths...> [C_TOO] [LINK <targets>])
# Generates one translation unit per header that includes only that header
# (self-containment check). With C_TOO, .h headers are also compiled as C11.
function(snd_add_header_checks target)
  cmake_parse_arguments(H "C_TOO" "BASE_DIR" "HEADERS;LINK" ${ARGN})
  set(srcs "")
  foreach(h IN LISTS H_HEADERS)
    string(MAKE_C_IDENTIFIER "${h}" id)
    set(cpp "${CMAKE_CURRENT_BINARY_DIR}/${target}/${id}.cpp")
    file(CONFIGURE OUTPUT "${cpp}" CONTENT "#include <${h}>\n#include <${h}> /* include guard check */\nint snd_header_check_${id}_cpp = 0;\n")
    list(APPEND srcs "${cpp}")
    if(H_C_TOO AND h MATCHES "\\.h$")
      set(c "${CMAKE_CURRENT_BINARY_DIR}/${target}/${id}.c")
      file(CONFIGURE OUTPUT "${c}" CONTENT "#include <${h}>\n#include <${h}>\nint snd_header_check_${id}_c = 0;\n")
      list(APPEND srcs "${c}")
    endif()
  endforeach()
  add_library(${target} OBJECT ${srcs})
  snd_apply_options(${target})
  target_link_libraries(${target} PRIVATE ${H_LINK})
endfunction()
