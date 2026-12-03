cmake_minimum_required(VERSION 3.16)
project(gbc_emu C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_package(SDL2 REQUIRED)

add_executable(gbc_emu
    src/main.c
    src/demo_rom.c
    src/config.c
    src/cpu.c
    src/mmu.c
    src/mbc.c
    src/ppu.c
    src/apu.c
    src/timer.c
    src/joypad.c
    src/sdl_frontend.c
)

target_include_directories(gbc_emu PRIVATE include ${SDL2_INCLUDE_DIRS})

if (TARGET SDL2::SDL2)
    target_link_libraries(gbc_emu PRIVATE SDL2::SDL2)
else()
    target_link_libraries(gbc_emu PRIVATE ${SDL2_LIBRARIES})
endif()

if (WIN32)
    target_sources(gbc_emu PRIVATE src/app.rc)
    target_link_libraries(gbc_emu PRIVATE user32 gdi32 shell32 comdlg32 comctl32)
endif()

if (MSVC)
    target_compile_options(gbc_emu PRIVATE /O2 /W4)
else()
    target_compile_options(gbc_emu PRIVATE -Wall -Wextra -Wpedantic -O3)
    if (CMAKE_BUILD_TYPE STREQUAL "Release")
        target_compile_options(gbc_emu PRIVATE -flto)
    endif()
endif()
