# Installs the clickable "Xell Terminal" and "Xell IDE" entries.
#
#   cmake -DBIN_DIR=<dir with xell-terminal> -DDATA_DIR=<share dir>
#         -DAPPS_DIR=<macOS only> -DICON_DIR=<repo Icons/> -P launchers.cmake
#
#   Linux    .desktop files + hicolor icons under DATA_DIR
#   macOS    "Xell Terminal.app" / "Xell IDE.app" under APPS_DIR
#   Windows  Start Menu shortcuts to xell-terminal-gui.exe / xell-ide.exe
#
# Used by `cmake --install` and by install.sh. Honours DESTDIR.

foreach(var BIN_DIR DATA_DIR ICON_DIR)
    if(NOT ${var})
        message(FATAL_ERROR "launchers.cmake: ${var} is not set")
    endif()
endforeach()

set(_templates "${CMAKE_CURRENT_LIST_DIR}")
set(_root "$ENV{DESTDIR}")

foreach(KEY terminal ide)
    if(KEY STREQUAL "ide")
        set(NAME "Xell IDE")
        set(ARG "--ide")
        set(COMMENT "Editor and IDE for Xell")
        set(CATEGORIES "Development;IDE;")
    else()
        set(NAME "Xell Terminal")
        set(ARG "")
        set(COMMENT "Terminal with the Xell shell")
        set(CATEGORIES "System;TerminalEmulator;")
    endif()
    set(APP_ID "xell-${KEY}")

    if(WIN32)
        if(KEY STREQUAL "ide")
            set(_exe "${BIN_DIR}/xell-ide.exe")
        else()
            set(_exe "${BIN_DIR}/xell-terminal-gui.exe")
        endif()
        file(TO_NATIVE_PATH "${_exe}" _exe)
        # PowerShell statements separated by newlines: ';' would split a CMake list.
        string(REPLACE "'" "''" _exe "${_exe}")
        set(_ps "$s = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path ([Environment]::GetFolderPath('Programs')) '${NAME}.lnk'))
$s.TargetPath = '${_exe}'
$s.Description = '${COMMENT}'
$s.Save()")
        execute_process(COMMAND powershell -NoProfile -Command "${_ps}" RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(WARNING "Could not create the Start Menu shortcut for ${NAME}")
        endif()
    elseif(APPLE)
        if(NOT APPS_DIR)
            message(FATAL_ERROR "launchers.cmake: APPS_DIR is not set")
        endif()
        set(_app "${_root}${APPS_DIR}/${NAME}.app/Contents")
        set(EXEC "${BIN_DIR}/xell-terminal")
        file(MAKE_DIRECTORY "${_app}/MacOS" "${_app}/Resources")
        configure_file("${_templates}/Info.plist.in" "${_app}/Info.plist" @ONLY)
        configure_file("${_templates}/macos-launcher.sh.in" "${_app}/MacOS/${APP_ID}" @ONLY)
        file(CHMOD "${_app}/MacOS/${APP_ID}" PERMISSIONS
             OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
        file(COPY_FILE "${ICON_DIR}/${APP_ID}.icns" "${_app}/Resources/${APP_ID}.icns")
        message(STATUS "Installed: ${_root}${APPS_DIR}/${NAME}.app")
    else()
        set(EXEC "\"${BIN_DIR}/xell-terminal\"")
        if(ARG)
            string(APPEND EXEC " ${ARG} %f")
        endif()
        # An absolute Icon= path: a running desktop does not notice new theme
        # icons until its icon cache is rebuilt.
        set(ICON_PATH "${DATA_DIR}/icons/hicolor/256x256/apps/${APP_ID}.png")
        configure_file("${_templates}/xell.desktop.in"
                       "${_root}${DATA_DIR}/applications/${APP_ID}.desktop" @ONLY)
        file(MAKE_DIRECTORY "${_root}${DATA_DIR}/icons/hicolor/256x256/apps")
        file(COPY_FILE "${ICON_DIR}/${APP_ID}.png"
             "${_root}${DATA_DIR}/icons/hicolor/256x256/apps/${APP_ID}.png")
        file(TOUCH_NOCREATE "${_root}${DATA_DIR}/icons/hicolor")
        message(STATUS "Installed: ${_root}${DATA_DIR}/applications/${APP_ID}.desktop")
    endif()
endforeach()
