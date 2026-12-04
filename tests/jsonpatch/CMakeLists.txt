# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.22)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(cici-json-patch-tests LANGUAGES CXX)
    enable_testing()
endif()

get_filename_component(_public_root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
add_executable(cicibase_json_patch_tests json_patch_tests.cpp)
target_compile_features(cicibase_json_patch_tests PRIVATE cxx_std_20)
target_include_directories(cicibase_json_patch_tests PRIVATE
    "${_public_root}/cicibase/include" "${_public_root}/3rd/include")
# Any accidental throwing JSON API aborts instead of being hidden by a test catch.
target_compile_definitions(cicibase_json_patch_tests PRIVATE JSON_NOEXCEPTION)
set_target_properties(cicibase_json_patch_tests PROPERTIES FOLDER "Tests")
if(MSVC)
    target_compile_options(cicibase_json_patch_tests PRIVATE /utf-8)
endif()
if(COMMAND cici_apply_debug_symbol_policy)
    cici_apply_debug_symbol_policy(cicibase_json_patch_tests)
endif()
add_test(NAME cicibase_json_patch_tests COMMAND cicibase_json_patch_tests)
set_tests_properties(cicibase_json_patch_tests PROPERTIES TIMEOUT 30)
