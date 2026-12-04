add_test(NAME native_observer_restart_lifetime COMMAND "$<TARGET_FILE:observer_restart>")
set_tests_properties(native_observer_restart_lifetime PROPERTIES
    TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
