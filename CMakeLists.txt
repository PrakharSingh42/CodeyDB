cmake_minimum_required(VERSION 3.10)
project(PrakharDB)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Collect source files
set(SOURCES
    src/main.cpp
    src/engine.cpp
    src/parser.cpp
    src/btree.cpp
)

# Create executable
add_executable(prakhardb ${SOURCES})

# Include directories
target_include_directories(prakhardb PRIVATE ${CMAKE_SOURCE_DIR}/src)

# Compiler flags
if(MSVC)
    target_compile_options(prakhardb PRIVATE /W4)
else()
    target_compile_options(prakhardb PRIVATE -Wall -Wextra -std=c++17)
endif()

# Link filesystem library if needed (older compilers)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9.0)
    target_link_libraries(prakhardb stdc++fs)
endif()