add_test(NAME native_observer_menu_snapshot_reentry COMMAND "$<TARGET_FILE:observer_menu_snapshot>")
set_tests_properties(native_observer_menu_snapshot_reentry PROPERTIES
    TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
