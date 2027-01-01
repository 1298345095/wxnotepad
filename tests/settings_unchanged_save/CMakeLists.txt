add_test(NAME settings_unchanged_save_io COMMAND settings_unchanged_save)
set_tests_properties(settings_unchanged_save_io PROPERTIES TIMEOUT 30)
if(WXNOTEPAD_ENABLE_COVERAGE)
    # The 32-scenario settings I/O suite (including 4,000 recent files and
    # 1,200 window positions) reached 29-30s under CPU contention with -O0
    # coverage instrumentation. Keep the ordinary build's 30s timeout.
    set_tests_properties(settings_unchanged_save_io PROPERTIES TIMEOUT 90)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.27)
        set_tests_properties(settings_unchanged_save_io PROPERTIES TIMEOUT_SIGNAL_NAME SIGQUIT)
    endif()
endif()
add_test(NAME settings_unchanged_exit_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_SOURCE_DIR}/tests/settings_unchanged_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(settings_unchanged_exit_process PROPERTIES TIMEOUT 45)
add_test(NAME settings_overlapping_writes COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_SOURCE_DIR}/tests/settings_overlapping_writes.py" "$<TARGET_FILE:settings_unchanged_save>")
set_tests_properties(settings_overlapping_writes PROPERTIES TIMEOUT 40)
