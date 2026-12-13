# Runs Sonus tests for Augur (.augur/tests.jsonl, runner "command").
#
#   cmake -DSND_DOMAIN=<business domain> -P tools/augur/run_test.cmake
#   cmake -DSND_TIMING=ON -P tools/augur/run_test.cmake
#   cmake -DSND_TEST=<ctest name> [-DSND_CONFIG=Debug|Release] [-DSND_TARGETS=a;b] -P tools/augur/run_test.cmake
#
# SND_DOMAIN runs every test of one domain in Debug, as listed in .augur/domain-tests.json
# (written by tools/augur/sync_ledger.mjs). SND_TIMING runs the timing / load tests
# (.augur/timing-tests.json) in Release, one at a time: they measure the machine as much
# as the code, so they are not in the review ledger and are checked on a quiet machine.
# SND_TEST runs one test (for a manual check).
#
# Run from the repository root. The build directory is build-augur-<config> next to
# this repository's sources; it is configured on first use (tests and the tool core
# on, the libopus submodule initialized if empty) and reused afterwards, so later
# runs only build incrementally. Only the targets the tests run are built. The exit
# status is non-zero when a test failed, timed out or did not exist.
cmake_minimum_required(VERSION 3.29)

get_filename_component(_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

function(_snd_run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE _r)
  if(NOT _r EQUAL 0)
    string(REPLACE ";" " " _cmd "${ARGN}")
    message(FATAL_ERROR "run_test.cmake: '${_cmd}' failed (${_r})")
  endif()
endfunction()

# Locks shared by every run_test.cmake of this checkout. Tests of several domains may
# start at once in a fresh checkout: one process configures and builds (about 40 minutes
# with MSVC) while the others wait. embed_subproject deletes and rebuilds one nested
# build directory, so two domains must not run it at the same time either.
set(_lock_dir "${_root}/build-augur-debug")
set(_lock_timeout 6000)

function(_snd_lock name)
  file(MAKE_DIRECTORY "${_lock_dir}")
  file(LOCK "${_lock_dir}/augur-${name}.lock" GUARD PROCESS TIMEOUT ${_lock_timeout} RESULT_VARIABLE _lock)
  if(NOT _lock EQUAL 0)
    message(FATAL_ERROR "run_test.cmake: could not lock ${_lock_dir}/augur-${name}.lock (${_lock})")
  endif()
endfunction()

function(_snd_unlock name)
  file(LOCK "${_lock_dir}/augur-${name}.lock" RELEASE)
endfunction()

# Configures (once) and builds `targets` in build-augur-<config>. The caller holds the
# build lock. The stamp is written only after a configure that succeeded, so a configure
# that failed halfway (CMakeCache.txt but no projects) is redone instead of every later
# build failing.
function(_snd_build config targets)
  string(TOLOWER "${config}" _cfg)
  set(_bin "${_root}/build-augur-${_cfg}")
  set(_stamp "${_bin}/augur-configured.stamp")
  file(MAKE_DIRECTORY "${_bin}")
  if(NOT EXISTS "${_stamp}")
    # libopus is a pinned submodule (third_party/opus.md). A review checkout has it empty.
    if(NOT EXISTS "${_root}/third_party/opus/opus_sources.mk")
      _snd_run(git -C "${_root}" submodule update --init third_party/opus)
    endif()
    set(_args -S "${_root}" -B "${_bin}" -DSND_BUILD_TESTS=ON -DSND_BUILD_TOOL_CORE=ON
              "-DCMAKE_BUILD_TYPE=${config}")
    # Windows: CMake's default generator, the newest Visual Studio installed (a fixed
    # version fails on a host that has another one). -A only applies to Visual Studio,
    # so it is left out when CMAKE_GENERATOR names another generator.
    if(CMAKE_HOST_WIN32 AND ("$ENV{CMAKE_GENERATOR}" STREQUAL "" OR "$ENV{CMAKE_GENERATOR}" MATCHES "^Visual Studio"))
      list(APPEND _args -A x64)
    endif()
    _snd_run(${CMAKE_COMMAND} ${_args})
    file(TOUCH "${_stamp}")
  endif()
  set(_build ${CMAKE_COMMAND} --build "${_bin}" --config "${config}" --parallel)
  if(targets)
    list(APPEND _build --target ${targets})
  endif()
  _snd_run(${_build})
endfunction()

# Runs the named tests of one configuration. `parallel` runs them on half the cores
# (several domain blocks may run at once on the review host); otherwise one at a time.
# `tag` names the test list file. Returns ctest's status (0 when `names` is empty).
function(_snd_ctest config names parallel tag out_result)
  if(NOT names)
    set(${out_result} 0 PARENT_SCOPE)
    return()
  endif()
  string(TOLOWER "${config}" _cfg)
  set(_bin "${_root}/build-augur-${_cfg}")
  set(_list "${_bin}/augur-tests-${tag}.txt")
  string(REPLACE ";" "\n" _text "${names}")
  file(WRITE "${_list}" "${_text}\n")
  set(_jobs 1)
  if(parallel)
    cmake_host_system_information(RESULT _cores QUERY NUMBER_OF_LOGICAL_CORES)
    math(EXPR _jobs "${_cores} / 2")
    if(_jobs LESS 2)
      set(_jobs 2)
    endif()
  endif()
  execute_process(
    COMMAND ctest --test-dir "${_bin}" -C "${config}" --tests-from-file "${_list}" --no-tests=error
            --parallel ${_jobs} --output-on-failure --timeout 900
    RESULT_VARIABLE _r)
  set(${out_result} "${_r}" PARENT_SCOPE)
endfunction()

# JSON array `key` of `json` -> CMake list.
function(_snd_array json key out)
  set(_items "")
  string(JSON _n LENGTH "${json}" "${key}")
  if(_n GREATER 0)
    math(EXPR _last "${_n} - 1")
    foreach(_i RANGE ${_last})
      string(JSON _v GET "${json}" "${key}" ${_i})
      list(APPEND _items "${_v}")
    endforeach()
  endif()
  set(${out} "${_items}" PARENT_SCOPE)
endfunction()

function(_snd_read_json file out)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "run_test.cmake: ${file} is missing (run node tools/augur/sync_ledger.mjs)")
  endif()
  file(READ "${file}" _json)
  set(${out} "${_json}" PARENT_SCOPE)
endfunction()

if(SND_DOMAIN)
  _snd_read_json("${_root}/.augur/domain-tests.json" _json)
  string(JSON _entry ERROR_VARIABLE _err GET "${_json}" "${SND_DOMAIN}")
  if(_err)
    message(FATAL_ERROR "run_test.cmake: no tests for domain '${SND_DOMAIN}' in .augur/domain-tests.json")
  endif()
  _snd_array("${_entry}" tests _tests)
  _snd_array("${_entry}" targets _targets)
  set(_embed "")
  if("embed_subproject" IN_LIST _tests)
    list(REMOVE_ITEM _tests embed_subproject)
    set(_embed embed_subproject)
  endif()

  _snd_lock(build)
  _snd_build(Debug "${_targets}")
  _snd_unlock(build)
  _snd_ctest(Debug "${_tests}" ON "${SND_DOMAIN}" _result)
  set(_embed_result 0)
  if(_embed)
    _snd_lock(embed)
    _snd_ctest(Debug "${_embed}" OFF "${SND_DOMAIN}-embed" _embed_result)
    _snd_unlock(embed)
  endif()
  if(NOT _result EQUAL 0 OR NOT _embed_result EQUAL 0)
    message(FATAL_ERROR "run_test.cmake: domain ${SND_DOMAIN} failed (tests ${_result}, embed_subproject ${_embed_result})")
  endif()
  return()
endif()

if(SND_TIMING)
  _snd_read_json("${_root}/.augur/timing-tests.json" _json)
  _snd_array("${_json}" tests _tests)
  _snd_array("${_json}" targets _targets)
  _snd_lock(build)
  _snd_build(Release "${_targets}")
  _snd_ctest(Release "${_tests}" OFF timing _result)
  _snd_unlock(build)
  if(NOT _result EQUAL 0)
    message(FATAL_ERROR "run_test.cmake: timing tests failed (${_result})")
  endif()
  return()
endif()

if(NOT SND_TEST)
  message(FATAL_ERROR "run_test.cmake: pass -DSND_DOMAIN=<domain>, -DSND_TIMING=ON or -DSND_TEST=<ctest test name>")
endif()
if(NOT SND_CONFIG)
  set(SND_CONFIG Debug)
endif()
if(NOT SND_CONFIG MATCHES "^(Debug|Release)$")
  message(FATAL_ERROR "run_test.cmake: SND_CONFIG must be Debug or Release, not '${SND_CONFIG}'")
endif()
_snd_lock(build)
_snd_build(${SND_CONFIG} "${SND_TARGETS}")
_snd_unlock(build)
_snd_ctest(${SND_CONFIG} "${SND_TEST}" OFF "test-${SND_TEST}" _result)
if(NOT _result EQUAL 0)
  message(FATAL_ERROR "run_test.cmake: ${SND_TEST} (${SND_CONFIG}) failed (${_result})")
endif()
