# Standalone: `cmake -S xell-terminal/src/term -B build-term` builds just the
# engine and its tests (no SDL, no other dependencies).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(XellTermCore LANGUAGES CXX)
    include(${CMAKE_CURRENT_LIST_DIR}/../../../cmake/FastLinker.cmake)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(XELL_TERM_STANDALONE ON)
endif()

# =============================================================================
# xell-term-core — the shell-agnostic terminal engine (no SDL, no UI)
# =============================================================================
# grid/      cells, lines, screen, scrollback, reflow
# parser/    bytes -> VtHandler calls
# emulator/  VT/xterm semantics, modes, palette, char widths
# input/     key / mouse / paste encoders
# pty/       forkpty / ConPTY
# session/   one tab: PTY + emulator + reader thread + viewport + selection
# =============================================================================

set(XELL_TERM_CORE_SOURCES
    grid/screen.cpp
    grid/reflow.cpp
    parser/vt_parser.cpp
    emulator/terminal.cpp
    emulator/palette.cpp
    emulator/charwidth.cpp
    input/encoders.cpp
    session/profile.cpp
    session/terminal_session.cpp
)

if(WIN32)
    list(APPEND XELL_TERM_CORE_SOURCES pty/pty_win.cpp)
else()
    list(APPEND XELL_TERM_CORE_SOURCES pty/pty_unix.cpp)
endif()

add_library(xell-term-core STATIC ${XELL_TERM_CORE_SOURCES})
target_compile_features(xell-term-core PUBLIC cxx_std_17)
# Consumers include engine headers as "term/session/terminal_session.hpp".
target_include_directories(xell-term-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)

if(MSVC)
    target_compile_options(xell-term-core PUBLIC /utf-8)
endif()

find_package(Threads REQUIRED)
target_link_libraries(xell-term-core PUBLIC Threads::Threads)
if(UNIX)
    target_link_libraries(xell-term-core PUBLIC util) # forkpty
endif()

if(XELL_TERM_STANDALONE)
    enable_testing()
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../tests/term ${CMAKE_CURRENT_BINARY_DIR}/tests)
endif()
