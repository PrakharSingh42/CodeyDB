cmake_minimum_required(VERSION 3.10)
project(CodeyDB CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(SANITIZE "Build with address and undefined behaviour sanitizers" OFF)

if(NOT MSVC)
    add_compile_options(-Wall -Wextra)
endif()
if(SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -g)
    link_libraries(-fsanitize=address,undefined)
endif()

# The file layer uses POSIX calls (Linux and macOS)
add_library(codeydb_lib
    src/file.cpp
    src/storage.cpp
    src/btree.cpp
    src/parser.cpp
    src/engine.cpp
    src/inspect.cpp
    src/state.cpp
)
target_include_directories(codeydb_lib PUBLIC ${CMAKE_SOURCE_DIR}/src)

add_executable(codeydb src/main.cpp)
target_link_libraries(codeydb codeydb_lib)

enable_testing()
add_executable(test_runner
    tests/main.cpp
    tests/test_sql.cpp
    tests/test_storage.cpp
    tests/test_history.cpp
    tests/test_damage.cpp
)
target_link_libraries(test_runner codeydb_lib)
add_test(NAME CodeyDbTests COMMAND test_runner)
