add_test(NAME native_observer_hidden_startup COMMAND "$<TARGET_FILE:observer_hidden_startup>")
set_tests_properties(native_observer_hidden_startup PROPERTIES
    TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
