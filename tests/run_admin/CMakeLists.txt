# Root-directory add_test registrations precede every subdirectory at CTest
# expansion time. This final subdirectory preserves every existing case index.
add_test(NAME native_run_admin_menu_and_cancel COMMAND "$<TARGET_FILE:run_admin>")
set_tests_properties(native_run_admin_menu_and_cancel PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
if(WIN32)
    add_test(NAME native_run_admin_menu_and_cancel_zh_CN COMMAND "$<TARGET_FILE:run_admin>" 2052)
    add_test(NAME native_run_admin_menu_and_cancel_zh_TW COMMAND "$<TARGET_FILE:run_admin>" 1028)
    set_tests_properties(native_run_admin_menu_and_cancel_zh_CN native_run_admin_menu_and_cancel_zh_TW
        PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    add_test(NAME native_run_admin_medium_cannot_acknowledge COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${PROJECT_SOURCE_DIR}/tests/run_admin_ready_process.py" "$<TARGET_FILE:wxnotepad>")
    set_tests_properties(native_run_admin_medium_cannot_acknowledge PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
