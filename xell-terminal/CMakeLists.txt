cmake_minimum_required(VERSION 3.16)
project(XellTerminal LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---- Find or Fetch SDL3 and SDL3_ttf ----------------------------------------

include(FetchContent)

find_package(SDL3 CONFIG QUIET)
if(NOT SDL3_FOUND)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        release-3.2.10
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(SDL3)
endif()

find_package(SDL3_ttf CONFIG QUIET)
if(NOT SDL3_ttf_FOUND)
    set(SDLTTF_SAMPLES OFF CACHE BOOL "" FORCE)
    set(SDLTTF_TESTS OFF CACHE BOOL "" FORCE)
    set(SDLTTF_PLUTOSVG OFF CACHE BOOL "" FORCE)
    find_package(Freetype QUIET)
    if(Freetype_FOUND)
        set(SDLTTF_VENDORED OFF CACHE BOOL "" FORCE)
    else()
        set(SDLTTF_VENDORED ON CACHE BOOL "" FORCE)
    endif()
    FetchContent_Declare(
        SDL3_ttf
        GIT_REPOSITORY https://github.com/libsdl-org/SDL_ttf.git
        GIT_TAG        release-3.2.2
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(SDL3_ttf)
endif()

# ---- Source files ------------------------------------------------------------

# Xell core sources needed by the terminal IDE (lexer for syntax highlighting)
set(XELL_CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src")

set(XELL_CORE_SOURCES
    ${XELL_CORE_DIR}/lexer/lexer.cpp
)

set(TERMINAL_SOURCES
    src/main.cpp
    src/terminal/screen_buffer.cpp
    src/terminal/vt_parser.cpp
    src/terminal/input_handler.cpp
    src/renderer/renderer.cpp
    src/renderer/ui_renderer.cpp
    src/renderer/window_chrome.cpp
    src/renderer/window_backdrop.cpp
    src/renderer/backdrop_blur.cpp
    src/settings/settings_paths.cpp
    src/settings/theme_manager.cpp
    src/settings/keymap_manager.cpp
    src/settings/settings_panel.cpp
    src/ui/ide_shell.cpp
    src/theme/theme.cpp
    ${XELL_CORE_SOURCES}
)

# Platform-specific PTY implementation
if(WIN32)
    list(APPEND TERMINAL_SOURCES src/pty/pty_win.cpp)
else()
    list(APPEND TERMINAL_SOURCES src/pty/pty_unix.cpp)
endif()

# ---- Executable --------------------------------------------------------------

add_executable(xell-terminal ${TERMINAL_SOURCES})

target_include_directories(xell-terminal PRIVATE src)

# Include Xell core headers (for lexer, token, etc.)
target_include_directories(xell-terminal PRIVATE ${XELL_CORE_DIR})

# ---- Link libraries ----------------------------------------------------------

target_link_libraries(xell-terminal PRIVATE SDL3::SDL3 SDL3_ttf::SDL3_ttf)

# Platform-specific libraries
if(WIN32)
    target_link_libraries(xell-terminal PRIVATE kernel32 user32)
elseif(APPLE)
    target_link_libraries(xell-terminal PRIVATE util)
else()
    # Linux: util for forkpty, pthread for threads
    target_link_libraries(xell-terminal PRIVATE util pthread)
endif()

# ---- Copy font asset to build directory --------------------------------------

set(FONT_SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf")
set(FONT_DST "${CMAKE_CURRENT_BINARY_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf")
set(INTER_REG_SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf")
set(INTER_REG_DST "${CMAKE_CURRENT_BINARY_DIR}/assets/fonts/Inter-Regular.ttf")
set(INTER_SEMI_SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter-SemiBold.ttf")
set(INTER_SEMI_DST "${CMAKE_CURRENT_BINARY_DIR}/assets/fonts/Inter-SemiBold.ttf")

add_custom_command(TARGET xell-terminal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/assets/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${FONT_SRC}" "${FONT_DST}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${INTER_REG_SRC}" "${INTER_REG_DST}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${INTER_SEMI_SRC}" "${INTER_SEMI_DST}"
    COMMENT "Copying fonts to build directory"
)

# ---- Copy terminal_colors.json to build directory ----------------------------

set(COLORS_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../Extensions/xell-vscode/color_customizer/terminal_colors.json")
set(COLORS_DST "${CMAKE_CURRENT_BINARY_DIR}/assets/terminal_colors.json")

add_custom_command(TARGET xell-terminal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${COLORS_SRC}" "${COLORS_DST}"
    COMMENT "Copying terminal_colors.json to build directory"
)

# ---- Copy language_data.json to build directory (autocomplete data) ----------

set(LANGDATA_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../Extensions/xell-vscode/src/server/language_data.json")
set(LANGDATA_DST "${CMAKE_CURRENT_BINARY_DIR}/assets/language_data.json")

add_custom_command(TARGET xell-terminal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LANGDATA_SRC}" "${LANGDATA_DST}"
    COMMENT "Copying language_data.json to build directory"
)

# ---- Copy xell snippets to build directory (snippet templates) ---------------

set(SNIPPETS_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../Extensions/xell-vscode/snippets/xell.json")
set(SNIPPETS_DST "${CMAKE_CURRENT_BINARY_DIR}/assets/xell_snippets.json")

add_custom_command(TARGET xell-terminal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SNIPPETS_SRC}" "${SNIPPETS_DST}"
    COMMENT "Copying xell_snippets.json to build directory"
)

# ---- Copy .xell-theme.json files to build directory -------------------------

add_custom_command(TARGET xell-terminal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/assets/themes"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets/themes" "${CMAKE_CURRENT_BINARY_DIR}/assets/themes"
    COMMENT "Copying IDE themes to build directory"
)

# ---- Install -----------------------------------------------------------------

install(TARGETS xell-terminal DESTINATION bin)
install(DIRECTORY assets/fonts/ DESTINATION share/xell-terminal/fonts
    FILES_MATCHING PATTERN "*.ttf")
install(DIRECTORY assets/themes/ DESTINATION share/xell-terminal/themes
    FILES_MATCHING PATTERN "*.xell-theme.json")
