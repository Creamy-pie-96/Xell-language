add_executable(xell-term-tests
    test_main.cpp
    test_parser.cpp
    test_emulator.cpp
    test_reflow.cpp
    test_encoders.cpp
    test_session.cpp
)
target_link_libraries(xell-term-tests PRIVATE xell-term-core)
add_test(NAME xell-term-tests COMMAND xell-term-tests)
