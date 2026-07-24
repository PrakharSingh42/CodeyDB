cmake_minimum_required(VERSION 3.10)
project(PrakharDB)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(DB_SOURCES
    src/engine.cpp
    src/parser.cpp
    src/btree.cpp
)

add_library(prakhardb_lib ${DB_SOURCES})

target_include_directories(prakhardb_lib PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

add_executable(prakhardb
    src/main.cpp
)

target_link_libraries(prakhardb
    prakhardb_lib
)

enable_testing()

add_executable(test_runner
    tests/test_runner.cpp
    tests/test_btree.cpp
)

target_link_libraries(test_runner
    prakhardb_lib
)

add_test(NAME EngineTests COMMAND test_runner)

if(MSVC)
    target_compile_options(prakhardb PRIVATE /W4)
    target_compile_options(test_runner PRIVATE /W4)
else()
    target_compile_options(prakhardb PRIVATE -Wall -Wextra)
    target_compile_options(test_runner PRIVATE -Wall -Wextra)
endif()