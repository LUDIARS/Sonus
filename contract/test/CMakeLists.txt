snd_add_test(contract_test
  SOURCES
    hash_test.cpp
    api_types_test.cpp
    c_api_check.c
    schema_test.cpp
    commands_test.cpp
    format_test.cpp
    contract11_test.cpp
    contract11_internal_test.cpp
    contract11_mixed_test.cpp
    contract13_test.cpp
    contract14_test.cpp
  LINK sonus_contract)

# The C file must really be compiled as C11 with all warnings.
set_source_files_properties(c_api_check.c PROPERTIES LANGUAGE C)

# Compile-time ownership detection: this target must NOT compile.
add_executable(contract_schema_violation EXCLUDE_FROM_ALL schema_violation.cpp)
target_link_libraries(contract_schema_violation PRIVATE sonus_contract)
snd_apply_options(contract_schema_violation)
add_test(NAME contract_schema_violation_rejected
  COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target contract_schema_violation)
set_tests_properties(contract_schema_violation_rejected PROPERTIES WILL_FAIL TRUE TIMEOUT 300)

add_executable(contract_undeclared_read EXCLUDE_FROM_ALL schema_undeclared_read.cpp)
target_link_libraries(contract_undeclared_read PRIVATE sonus_contract)
snd_apply_options(contract_undeclared_read)
add_test(NAME contract_undeclared_read_rejected
  COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target contract_undeclared_read)
set_tests_properties(contract_undeclared_read_rejected PROPERTIES WILL_FAIL TRUE TIMEOUT 300)

# Independent self-check of contract 1.1 (test owner).
snd_add_test(contract_indep11_test SOURCES indep_contract11_test.cpp LINK sonus_contract)

# Independent tests of contract 1.3 (FINAL.md §1, WP-01 test owner). The same source is compiled a second
# time into the executable (INDEP13_SECOND_TU: sonus.hpp / commands.hpp in two translation units) and,
# syntax only, as C11 and as C++17 with conversion warnings (snd/sonus.h is used by C and C++17 games).
set(_indep13_src "${CMAKE_CURRENT_SOURCE_DIR}/indep_contract13_test.cpp")
set(_indep13_tu2 "${CMAKE_CURRENT_BINARY_DIR}/indep_contract13_second_tu.cpp")
file(CONFIGURE OUTPUT "${_indep13_tu2}"
     CONTENT "#define INDEP13_SECOND_TU 1\n#include \"${_indep13_src}\"\n")
snd_add_test(contract_indep13_test SOURCES indep_contract13_test.cpp "${_indep13_tu2}" LINK sonus_contract)
target_compile_definitions(contract_indep13_test PRIVATE
  INDEP13_TYPES_H="${PROJECT_SOURCE_DIR}/contract/public/include/snd/types.h"
  INDEP13_SONUS_HPP="${PROJECT_SOURCE_DIR}/contract/public/include/snd/sonus.hpp")
if(NOT MSVC)
  set(_indep13_flags -fsyntax-only -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror
      -I${PROJECT_SOURCE_DIR}/contract/public/include)
  add_test(NAME contract_indep13_c11_header
    COMMAND ${CMAKE_C_COMPILER} -x c -std=c11 ${_indep13_flags} ${_indep13_src})
  add_test(NAME contract_indep13_cxx17_header
    COMMAND ${CMAKE_CXX_COMPILER} -x c++ -std=c++17 -DINDEP13_HEADER_ONLY=1 ${_indep13_flags} ${_indep13_src})
endif()

# spec/interface/bank-format.md (the §6 chunk table and every column table) against SND_BANK_CHUNKS /
# SND_BANK_COLUMNS, read at run time (WP-09 fix, review finding format-2).
snd_add_test(contract_bank_format_doc_test SOURCES bank_format_doc_test.cpp LINK sonus_contract)
target_compile_definitions(contract_bank_format_doc_test PRIVATE
  SND_BANK_FORMAT_MD="${PROJECT_SOURCE_DIR}/spec/interface/bank-format.md")
