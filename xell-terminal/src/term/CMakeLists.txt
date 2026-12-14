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

find_package(Threads REQUIRED)
target_link_libraries(xell-term-core PUBLIC Threads::Threads)
if(UNIX AND NOT APPLE)
    target_link_libraries(xell-term-core PUBLIC util) # forkpty
endif()
