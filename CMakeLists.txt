cmake_minimum_required(VERSION 3.16)
project(Xell LANGUAGES CXX)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/FastLinker.cmake)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Sources contain UTF-8 text; make MSVC read them as UTF-8. Report the real
# __cplusplus (cpp-peglib checks it), allow big objects (interpreter.cpp).
if(MSVC)
    add_compile_options(/utf-8 /Zc:__cplusplus /bigobj /EHsc)
endif()
if(WIN32)
    # windows.h must not define min/max macros, and must not pull in the old
    # winsock.h (we use winsock2). _CRT_SECURE_NO_WARNINGS: getenv etc.
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

# ---- Core library (everything except main.cpp) ----
# The interpreter recurses several C++ frames per Xell call, up to
# RecursionError at depth 1000. With MSVC's or Apple clang's frame sizes that
# overflows the default stack (1 MB on Windows, 8 MB on macOS) and crashes
# first. Reserve 64 MB; pages are only committed when used.
if(MSVC)
    add_link_options(/STACK:67108864)
elseif(MINGW)
    add_link_options(-Wl,--stack,67108864)
elseif(APPLE)
    add_link_options(-Wl,-stack_size,0x4000000)
endif()

add_library(xell_lib
    src/lexer/lexer.cpp
    src/parser/parser.cpp
    src/interpreter/xobject.cpp
    src/interpreter/interpreter.cpp
    src/xobject/gc.cpp
    src/module/module_resolver.cpp
    src/os/fs.cpp
    src/os/env.cpp
    src/os/process.cpp
)
target_include_directories(xell_lib PUBLIC src)
if(WIN32)
    # POSIX shims (popen, localtime_r, setenv, ...) visible in every file.
    if(MSVC)
        target_compile_options(xell_lib PUBLIC "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/common/platform_compat.hpp")
    else()
        target_compile_options(xell_lib PUBLIC -include "${CMAKE_CURRENT_SOURCE_DIR}/src/common/platform_compat.hpp")
    endif()
    target_link_libraries(xell_lib PUBLIC ws2_32 iphlpapi psapi)
endif()

# ---- Main executable ----
add_executable(xell src/main.cpp)
target_link_libraries(xell xell_lib)

# ---- Install target (sudo make install) ----
install(TARGETS xell DESTINATION bin)

# Tab-completion specs for the Xell shell (git, docker, ...)
install(DIRECTORY assets/completions/
    DESTINATION share/xell/completions
    FILES_MATCHING PATTERN "*.json")

# Install customizer data to share directory
install(DIRECTORY Extensions/xell-vscode/color_customizer/
    DESTINATION share/xell/color_customizer
    FILES_MATCHING PATTERN "*.py" PATTERN "*.html" PATTERN "*.json")

# ---- Tests ----
enable_testing()

add_executable(parser_test test/parser_test.cpp)
target_link_libraries(parser_test xell_lib)
add_test(NAME parser_test COMMAND parser_test)

add_executable(error_test test/error_test.cpp)
target_link_libraries(error_test xell_lib)
add_test(NAME error_test COMMAND error_test)

add_executable(xobject_test test/xobject_test.cpp)
target_link_libraries(xobject_test xell_lib)
add_test(NAME xobject_test COMMAND xobject_test)

add_executable(interpreter_test test/interpreter_test.cpp)
target_link_libraries(interpreter_test xell_lib)
add_test(NAME interpreter_test COMMAND interpreter_test)

add_executable(os_test test/os_test.cpp)
target_link_libraries(os_test xell_lib)
add_test(NAME os_test COMMAND os_test)

add_executable(bring_test test/bring_test.cpp)
target_link_libraries(bring_test xell_lib)
add_test(NAME bring_test COMMAND bring_test)

add_executable(completion_test test/completion_test.cpp)
target_link_libraries(completion_test xell_lib)
add_test(NAME completion_test COMMAND completion_test)

add_executable(shell_test test/shell_test.cpp)
target_link_libraries(shell_test xell_lib)
add_test(NAME shell_test COMMAND shell_test)

add_executable(builtin_test test/builtin_test.cpp)
target_link_libraries(builtin_test xell_lib)
target_compile_definitions(builtin_test PRIVATE XELL_BINARY_PATH="$<TARGET_FILE:xell>")
add_dependencies(builtin_test xell)
add_test(NAME builtin_test COMMAND builtin_test)

add_executable(forloop_test test/forloop_test.cpp)
target_link_libraries(forloop_test xell_lib)
add_test(NAME forloop_test COMMAND forloop_test)

add_executable(datetime_regex_test test/datetime_regex_test.cpp)
target_link_libraries(datetime_regex_test xell_lib)
add_test(NAME datetime_regex_test COMMAND datetime_regex_test)

add_executable(fs_test test/fs_test.cpp)
target_link_libraries(fs_test xell_lib)
add_test(NAME fs_test COMMAND fs_test)

add_executable(textproc_test test/textproc_test.cpp)
target_link_libraries(textproc_test xell_lib)
add_test(NAME textproc_test COMMAND textproc_test)

add_executable(process_sysmon_test test/process_sysmon_test.cpp)
target_link_libraries(process_sysmon_test xell_lib)
add_test(NAME process_sysmon_test COMMAND process_sysmon_test)

add_executable(network_archive_test test/network_archive_test.cpp)
target_link_libraries(network_archive_test xell_lib)
add_test(NAME network_archive_test COMMAND network_archive_test)

add_executable(json_shell_test test/json_shell_test.cpp)
target_link_libraries(json_shell_test xell_lib)
add_test(NAME json_shell_test COMMAND json_shell_test)

add_executable(module_test test/module_test.cpp)
target_link_libraries(module_test xell_lib)
add_test(NAME module_test COMMAND module_test)

add_executable(casting_overload_test test/casting_overload_test.cpp)
target_link_libraries(casting_overload_test xell_lib)
add_test(NAME casting_overload_test COMMAND casting_overload_test)

add_executable(struct_test test/struct_test.cpp)
target_link_libraries(struct_test xell_lib)
add_test(NAME struct_test COMMAND struct_test)

add_executable(class_test test/class_test.cpp)
target_link_libraries(class_test xell_lib)
add_test(NAME class_test COMMAND class_test)

add_executable(access_test test/access_test.cpp)
target_link_libraries(access_test xell_lib)
add_test(NAME access_test COMMAND access_test)

add_executable(static_test test/static_test.cpp)
target_link_libraries(static_test xell_lib)
add_test(NAME static_test COMMAND static_test)

add_executable(property_test test/property_test.cpp)
target_link_libraries(property_test xell_lib)
add_test(NAME property_test COMMAND property_test)

add_executable(interface_test test/interface_test.cpp)
target_link_libraries(interface_test xell_lib)
add_test(NAME interface_test COMMAND interface_test)

add_executable(abstract_test test/abstract_test.cpp)
target_link_libraries(abstract_test xell_lib)
add_test(NAME abstract_test COMMAND abstract_test)

add_executable(mixin_test test/mixin_test.cpp)
target_link_libraries(mixin_test xell_lib)
add_test(NAME mixin_test COMMAND mixin_test)

add_executable(decorator_test test/decorator_test.cpp)
target_link_libraries(decorator_test xell_lib)
add_test(NAME decorator_test COMMAND decorator_test)

add_executable(magic_test test/magic_test.cpp)
target_link_libraries(magic_test xell_lib)
add_test(NAME magic_test COMMAND magic_test)

add_executable(kwargs_test test/kwargs_test.cpp)
target_link_libraries(kwargs_test xell_lib)
add_test(NAME kwargs_test COMMAND kwargs_test)

add_executable(let_be_test test/let_be_test.cpp)
target_link_libraries(let_be_test xell_lib)
add_test(NAME let_be_test COMMAND let_be_test)

add_executable(expr_loop_test test/expr_loop_test.cpp)
target_link_libraries(expr_loop_test xell_lib)
add_test(NAME expr_loop_test COMMAND expr_loop_test)

add_executable(debug_test test/debug_test.cpp)
target_link_libraries(debug_test xell_lib)
add_test(NAME debug_test COMMAND debug_test)

add_executable(debug_ipc_test test/debug_ipc_test.cpp)
target_link_libraries(debug_ipc_test xell_lib)
target_compile_definitions(debug_ipc_test PRIVATE XELL_BINARY_PATH="$<TARGET_FILE:xell>")
add_dependencies(debug_ipc_test xell)
add_test(NAME debug_ipc_test COMMAND debug_ipc_test)

add_executable(threading_test test/threading_test.cpp)
target_link_libraries(threading_test xell_lib)
add_test(NAME threading_test COMMAND threading_test)

add_executable(audit_class_variable_test test/audit_class_variable_test.cpp)
target_link_libraries(audit_class_variable_test xell_lib)
add_test(NAME audit_class_variable_test COMMAND audit_class_variable_test)

add_executable(peg_pipeline_test test/peg_pipeline_test.cpp)
target_link_libraries(peg_pipeline_test xell_lib)
target_compile_definitions(peg_pipeline_test PRIVATE XELL_BINARY_PATH="$<TARGET_FILE:xell>")
add_dependencies(peg_pipeline_test xell)
add_test(NAME peg_pipeline_test COMMAND peg_pipeline_test)

# ---- parser_diff_test: legacy Lexer/Parser vs PEG frontend (see PEG_FIX_PLAN.md) ----
# Needs a column-free copy of the IR serializer so only structure/lines are compared.
# Generated into the build tree; src/ir/module_ir.hpp itself is untouched.
file(READ ${CMAKE_SOURCE_DIR}/src/ir/module_ir.hpp XELL_IR_SRC)
string(REPLACE "\"../" "\"${CMAKE_SOURCE_DIR}/src/" XELL_IR_SRC "${XELL_IR_SRC}")
string(REPLACE "writeI64(o, sp.col);" "(void)sp.col;" XELL_IR_SRC "${XELL_IR_SRC}")
string(REPLACE "writeI64(o, sp.endLine);" "(void)0;" XELL_IR_SRC "${XELL_IR_SRC}")
string(REPLACE "writeI64(o, sp.endCol);" "(void)0;" XELL_IR_SRC "${XELL_IR_SRC}")
string(REPLACE "private:" "public:" XELL_IR_SRC "${XELL_IR_SRC}")
file(WRITE ${CMAKE_BINARY_DIR}/parser_diff_gen/ir/module_ir_nocol.hpp "${XELL_IR_SRC}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/ir/module_ir.hpp)

add_executable(parser_diff_test test/parser_diff_test.cpp)
target_link_libraries(parser_diff_test xell_lib)
target_include_directories(parser_diff_test PRIVATE ${CMAKE_BINARY_DIR}/parser_diff_gen)
target_compile_definitions(parser_diff_test PRIVATE
    XELL_BINARY_PATH="$<TARGET_FILE:xell>"
    XELL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_dependencies(parser_diff_test xell)
add_test(NAME parser_diff_test COMMAND parser_diff_test)

# Unit tests that parse through test/support/frontend.hpp (PEG by default) run a
# second time under the legacy frontend (XELL_TEST_FRONTEND=legacy): ctest -R '_legacy$'
set(XELL_DUAL_FRONTEND_TESTS
    abstract_test access_test audit_class_variable_test bring_test builtin_test casting_overload_test class_test datetime_regex_test decorator_test expr_loop_test forloop_test fs_test interface_test interpreter_test json_shell_test kwargs_test let_be_test magic_test mixin_test module_test network_archive_test process_sysmon_test property_test static_test struct_test textproc_test threading_test)
foreach(t IN LISTS XELL_DUAL_FRONTEND_TESTS)
    add_test(NAME ${t}_legacy COMMAND ${t})
    set_tests_properties(${t}_legacy PROPERTIES ENVIRONMENT "XELL_TEST_FRONTEND=legacy")
endforeach()
