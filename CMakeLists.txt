cmake_minimum_required(VERSION 3.10)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED True)

project(zx80_emul)

find_package(SDL2 CONFIG REQUIRED)
find_package(Threads REQUIRED)

set(CORE_SOURCES
    src/z80.cpp
    src/zx_tape.cpp
    src/zx80_memory.cpp
    src/zx80_keyboard.cpp
    src/utils.cpp
    src/tasm_opcode.cpp
)

add_executable(zx80_emul src/main.cpp ${CORE_SOURCES})
target_include_directories(zx80_emul PUBLIC include ${SDL2_INCLUDE_DIRS})
target_link_libraries(zx80_emul PRIVATE SDL2::SDL2 SDL2::SDL2main Threads::Threads)

# tests: CPU exerciser (ZEXDOC/ZEXALL) and headless ZX80/ZX81 runner
add_executable(cpm_test tests/cpm_test.cpp ${CORE_SOURCES})
target_include_directories(cpm_test PUBLIC include)

add_executable(zx_headless tests/zx_headless.cpp ${CORE_SOURCES})
target_include_directories(zx_headless PUBLIC include)
