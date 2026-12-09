add_test(NAME settings_unchanged_save_io COMMAND settings_unchanged_save)
set_tests_properties(settings_unchanged_save_io PROPERTIES TIMEOUT 30)
add_test(NAME settings_unchanged_exit_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_SOURCE_DIR}/tests/settings_unchanged_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(settings_unchanged_exit_process PROPERTIES TIMEOUT 45)
add_test(NAME settings_overlapping_writes COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_SOURCE_DIR}/tests/settings_overlapping_writes.py" "$<TARGET_FILE:settings_unchanged_save>")
set_tests_properties(settings_overlapping_writes PROPERTIES TIMEOUT 40)
