cmake_minimum_required(VERSION 3.16)
project(XellTerminal LANGUAGES C CXX)
include(${CMAKE_CURRENT_LIST_DIR}/../cmake/FastLinker.cmake)
# Objective-C++ (macOS window backdrop) must be enabled here, before any
# subproject (SDL) is added, or CMake leaves it half-configured.
if(APPLE)
    enable_language(OBJC OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Sources contain UTF-8 text; make MSVC read them as UTF-8.
if(MSVC)
    add_compile_options(/utf-8 /Zc:__cplusplus /bigobj /EHsc)
endif()
if(WIN32)
    # windows.h must not define min/max macros.
    add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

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

# ---- Find or Fetch cmark-gfm (AST-based Markdown + GFM) ---------------------
set(CMARK_TESTS OFF CACHE BOOL "" FORCE)
set(CMARK_STATIC ON CACHE BOOL "" FORCE)
set(CMARK_SHARED OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
FetchContent_Declare(
    cmark-gfm
    GIT_REPOSITORY https://github.com/github/cmark-gfm.git
    GIT_TAG        0.29.0.gfm.13
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(cmark-gfm)

# ---- Find or Fetch tree-sitter (C runtime for incremental AST & queries) -----
find_package(tree-sitter CONFIG QUIET)
if(NOT TARGET tree-sitter::tree-sitter AND NOT TARGET tree-sitter)
    FetchContent_Declare(
        treesitter
        GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter.git
        GIT_TAG        v0.25.3
        GIT_SHALLOW    TRUE
    )
    FetchContent_Populate(treesitter)
    add_library(tree-sitter STATIC
        "${treesitter_SOURCE_DIR}/lib/src/lib.c"
    )
    target_include_directories(tree-sitter PUBLIC
        "${treesitter_SOURCE_DIR}/lib/include"
    )
    target_include_directories(tree-sitter PRIVATE
        "${treesitter_SOURCE_DIR}/lib/src"
    )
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
    src/ui/terminal_view.cpp
    src/platform/child_process.cpp
    src/ui/terminal_input.cpp
    src/settings/terminal_settings.cpp
    src/renderer/renderer.cpp
    src/renderer/ui_renderer.cpp
    src/renderer/window_chrome.cpp
    src/renderer/window_backdrop.cpp
    src/renderer/backdrop_blur.cpp
    src/settings/settings_paths.cpp
    src/settings/workspace_config.cpp
    src/settings/theme_manager.cpp
    src/settings/keymap_manager.cpp
    src/settings/settings_panel.cpp
    src/settings/color_picker_popup.cpp
    src/ui/ide_shell.cpp
    src/ui/ui_button.cpp
    src/ui/file_icons.cpp
    src/ui/markdown_view.cpp
    src/ui/ai_panel.cpp
    src/ui/editor_minimap.cpp
    src/notebook/nxel_document.cpp
    src/notebook/nxel_kernel_client.cpp
    src/notebook/notebook_view.cpp
    src/theme/theme.cpp
    src/lang/jsonrpc_transport.cpp
    src/lang/treesitter_engine.cpp
    src/lang/lsp_client.cpp
    src/lang/dap_client.cpp
    src/lang/tool_manager.cpp
    ${XELL_CORE_SOURCES}
)

# ---- Terminal engine (shared by the terminal window and the IDE panel) -------
add_subdirectory(src/term)

option(XELL_BUILD_TERM_TESTS "Build the headless terminal engine tests" ON)
if(XELL_BUILD_TERM_TESTS)
    enable_testing()
    add_subdirectory(tests/term)

    # Portable child-process helper used by the IDE (REPL panel, debugger).
    add_executable(xell-platform-tests tests/platform/test_child_process.cpp src/platform/child_process.cpp)
    target_include_directories(xell-platform-tests PRIVATE src ${CMAKE_CURRENT_SOURCE_DIR}/../src)
    find_package(Threads REQUIRED)
    target_link_libraries(xell-platform-tests PRIVATE Threads::Threads)
    add_test(NAME xell-platform-tests COMMAND xell-platform-tests)
endif()

if(APPLE)
    list(APPEND TERMINAL_SOURCES src/renderer/window_backdrop_mac.mm)
endif()

# ---- Executable --------------------------------------------------------------

add_executable(xell-terminal ${TERMINAL_SOURCES})

target_include_directories(xell-terminal PRIVATE src)

# Include Xell core headers (for lexer, token, etc.)
target_include_directories(xell-terminal PRIVATE ${XELL_CORE_DIR})
target_include_directories(xell-terminal PRIVATE
    "${cmark-gfm_SOURCE_DIR}/src"
    "${cmark-gfm_SOURCE_DIR}/extensions"
    "${cmark-gfm_BINARY_DIR}/src"
    "${cmark-gfm_BINARY_DIR}/extensions"
)

# ---- Link libraries ----------------------------------------------------------

target_link_libraries(xell-terminal PRIVATE xell-term-core SDL3::SDL3 SDL3_ttf::SDL3_ttf libcmark-gfm-extensions_static libcmark-gfm_static tree-sitter ${CMAKE_DL_LIBS})

# ---- Optional 3D Pet Companion Extension (strictly isolated) -----------------
option(XELL_ENABLE_PET "Build native 3D pet companion extension" ON)
if(XELL_ENABLE_PET)
    find_package(OpenGL REQUIRED)

    FetchContent_Declare(
        glm
        GIT_REPOSITORY https://github.com/g-truc/glm.git
        GIT_TAG        1.0.1
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(glm)

    FetchContent_Declare(
        tinygltf
        GIT_REPOSITORY https://github.com/syoyo/tinygltf.git
        GIT_TAG        v2.9.5
        GIT_SHALLOW    TRUE
    )
    set(TINYGLTF_HEADER_ONLY ON CACHE BOOL "" FORCE)
    set(TINYGLTF_BUILD_LOADER_EXAMPLE OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(tinygltf)

    FetchContent_Declare(
        entt
        GIT_REPOSITORY https://github.com/skypjack/entt.git
        GIT_TAG        v3.14.0
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(entt)

    FetchContent_Declare(
        glad
        GIT_REPOSITORY https://github.com/Dav1dde/glad.git
        GIT_TAG        v0.1.36
        GIT_SHALLOW    TRUE
    )
    set(GLAD_PROFILE "core" CACHE STRING "" FORCE)
    set(GLAD_API "gl=4.5" CACHE STRING "" FORCE)
    set(GLAD_GENERATOR "c" CACHE STRING "" FORCE)
    FetchContent_MakeAvailable(glad)

    target_sources(xell-terminal PRIVATE
        extentions/PetsSystem/xell_pet_loader/src/pet_loader.cpp
        extentions/PetsSystem/xell_pet_loader/src/tinygltf_impl.cpp
        extentions/PetsSystem/engine_core/Renderer/Buffer.cpp
        extentions/PetsSystem/engine_core/Renderer/VertexArray.cpp
        extentions/PetsSystem/engine_core/Renderer/UniformBuffer.cpp
        extentions/PetsSystem/engine_core/Transform/Transform.cpp
        extentions/PetsSystem/engine_core/Shaders/Shader.cpp
        extentions/PetsSystem/runtime/pet_animator.cpp
        extentions/PetsSystem/runtime/pet_renderer.cpp
        extentions/PetsSystem/runtime/pet_environment.cpp
        extentions/PetsSystem/runtime/pet_types.cpp
        extentions/PetsSystem/runtime/pet_memory.cpp
        extentions/PetsSystem/runtime/pet_cursor.cpp
        extentions/PetsSystem/runtime/pet_cursor_zones.cpp
        extentions/PetsSystem/runtime/pet_navigator.cpp
        extentions/PetsSystem/runtime/pet_locomotion.cpp
        extentions/PetsSystem/runtime/pet_social.cpp
        extentions/PetsSystem/runtime/pet_brain.cpp
        extentions/PetsSystem/runtime/pet_controller.cpp
        extentions/PetsSystem/runtime/pet_emotes.cpp
        extentions/PetsSystem/runtime/pet_config.cpp
    )

    target_include_directories(xell-terminal PRIVATE
        extentions/PetsSystem/xell_pet_loader/include
        extentions/PetsSystem/engine_core
        extentions/PetsSystem/runtime
        src/third_party
        "${tinygltf_SOURCE_DIR}"
    )

    target_link_libraries(xell-terminal PRIVATE
        glm::glm
        EnTT::EnTT
        glad
        OpenGL::GL
    )

    target_compile_definitions(xell-terminal PRIVATE XELL_ENABLE_PET=1 GLM_ENABLE_EXPERIMENTAL=1 TINYGLTF_NO_STB_IMAGE_WRITE=1)

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extentions/PetsSystem/assets/free-low-poly-animals-cc0/GLB")
        add_custom_command(TARGET xell-terminal POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/assets/pets"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/extentions/PetsSystem/assets/free-low-poly-animals-cc0/GLB" "${CMAKE_CURRENT_BINARY_DIR}/assets/pets"
            COMMENT "Copying 3D pet GLB assets to build directory"
        )
    endif()
    # Default pets.json (seeds ~/.config/xell/pets.json on first run; the code has the same defaults)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extentions/PetsSystem/config/pets.json")
        add_custom_command(TARGET xell-terminal POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/assets/pets"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/extentions/PetsSystem/config/pets.json" "${CMAKE_CURRENT_BINARY_DIR}/assets/pets/pets.json"
            COMMENT "Copying default pets.json to build directory"
        )
    endif()
endif()

# Platform-specific libraries
if(WIN32)
    target_link_libraries(xell-terminal PRIVATE kernel32 user32)
elseif(APPLE)
    target_link_libraries(xell-terminal PRIVATE util "-framework Cocoa")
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

# ---- Copy languages.json to build directory (language registry) ------------

set(LANGREG_SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/languages.json")
set(LANGREG_DST "${CMAKE_CURRENT_BINARY_DIR}/assets/languages.json")

add_custom_command(TARGET xell-terminal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LANGREG_SRC}" "${LANGREG_DST}"
    COMMENT "Copying languages.json to build directory"
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/tree-sitter")
    add_custom_command(TARGET xell-terminal POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/assets/tree-sitter"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets/tree-sitter" "${CMAKE_CURRENT_BINARY_DIR}/assets/tree-sitter"
        COMMENT "Copying Tree-sitter grammars and queries to build directory"
    )
endif()

# ---- Copy .xell-theme.json files to build directory -------------------------

add_custom_command(TARGET xell-terminal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/assets/themes"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets/themes" "${CMAKE_CURRENT_BINARY_DIR}/assets/themes"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/assets/icons"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/xell.png" "${CMAKE_CURRENT_BINARY_DIR}/assets/icons/xell.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/nxel.png" "${CMAKE_CURRENT_BINARY_DIR}/assets/icons/nxel.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/xesy.png" "${CMAKE_CURRENT_BINARY_DIR}/assets/icons/xesy.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/xell-ide.png" "${CMAKE_CURRENT_BINARY_DIR}/assets/icons/xell-ide.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/xell-terminal.png" "${CMAKE_CURRENT_BINARY_DIR}/assets/icons/xell-terminal.png"
    COMMENT "Copying IDE themes and icons to build directory"
)

# ---- Clickable launchers ------------------------------------------------------

set(XELL_PACKAGING_DIR "${CMAKE_CURRENT_SOURCE_DIR}/packaging")
set(XELL_ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Icons")

if(WIN32)
    # Icon inside the exe (Explorer, Alt-Tab), plus windowed launchers.
    target_sources(xell-terminal PRIVATE packaging/xell-terminal.rc)
    add_executable(xell-terminal-gui WIN32 packaging/win_launcher.cpp packaging/xell-terminal.rc)
    add_executable(xell-ide WIN32 packaging/win_launcher.cpp packaging/xell-ide.rc)
    target_compile_definitions(xell-ide PRIVATE "XELL_LAUNCH_ARGS=L\"--ide\"")
    add_dependencies(xell-terminal-gui xell-terminal)
    add_dependencies(xell-ide xell-terminal)
    install(TARGETS xell-terminal-gui xell-ide DESTINATION bin)
endif()

# ---- Install -----------------------------------------------------------------

install(TARGETS xell-terminal DESTINATION bin)
install(CODE "
    execute_process(COMMAND \"${CMAKE_COMMAND}\"
        \"-DBIN_DIR=\${CMAKE_INSTALL_PREFIX}/bin\"
        \"-DDATA_DIR=\${CMAKE_INSTALL_PREFIX}/share\"
        \"-DAPPS_DIR=\${CMAKE_INSTALL_PREFIX}/Applications\"
        \"-DICON_DIR=${XELL_ICON_DIR}\"
        -P \"${XELL_PACKAGING_DIR}/launchers.cmake\"
        COMMAND_ERROR_IS_FATAL ANY)
")
install(DIRECTORY assets/fonts/ DESTINATION share/xell-terminal/fonts
    FILES_MATCHING PATTERN "*.ttf")
install(DIRECTORY assets/themes/ DESTINATION share/xell-terminal/themes
    FILES_MATCHING PATTERN "*.xell-theme.json")
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/xell.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/nxel.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/xesy.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/xell-ide.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../Icons/xell-terminal.png"
    DESTINATION share/xell-terminal/icons)
