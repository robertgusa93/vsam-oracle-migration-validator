cmake_minimum_required(VERSION 3.20)
project(vsam_oracle_migration_validator LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(vsam_core
    src/vsam_parser.cpp
    src/migration_transformer.cpp
    src/migration_validator.cpp
    src/csv_ledger_repository.cpp
)
target_include_directories(vsam_core PUBLIC
    include
)
target_compile_options(vsam_core PRIVATE -Wall -Wextra -Wpedantic)

include(FetchContent)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY
https://github.com/google/googletest.git
    GIT_TAG         v1.15.2
    GIT_SHALLOW     TRUE    
)
FetchContent_MakeAvailable(googletest)

enable_testing()

add_executable(vsam_validator
    src/main.cpp
)

target_link_libraries(vsam_validator PRIVATE vsam_core)
target_compile_options(vsam_validator PRIVATE -Wall -Wextra -Wpedantic)

add_executable(vsam_tests
    tests/vsam_parser_test.cpp
    tests/migration_transformer_test.cpp
    tests/migration_validator_test.cpp
    tests/csv_ledger_repository_test.cpp
)

target_link_libraries(vsam_tests PRIVATE
    vsam_core
    GTest::gtest_main
    GTest::gmock
)

target_compile_definitions(vsam_tests PRIVATE
    TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/data"
)

target_compile_options(vsam_tests PRIVATE -Wall -Wextra -Wpedantic)

include(GoogleTest)
gtest_discover_tests(vsam_tests)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(
        NAME McpServerProtocolTests
        COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_SOURCE_DIR}/tests -p "test_mcp_server.py" -v
    )
    set_tests_properties(McpServerProtocolTests PROPERTIES
        ENVIRONMENT "VSAM_VALIDATOR_BIN=$<TARGET_FILE:vsam_validator>"
    )
endif()
