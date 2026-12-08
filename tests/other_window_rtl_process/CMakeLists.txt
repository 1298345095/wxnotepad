# Append process acceptance after all pre-existing registrations.
foreach(scenario IN ITEMS lifecycle localized)
    add_test(NAME packaged_other_window_rtl_${scenario}
        COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${PROJECT_SOURCE_DIR}/tests/other_window_rtl_process.py" "$<TARGET_FILE:wxnotepad>"
            --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/other-window-rtl-${scenario}"
            --scenario "${scenario}")
    set_tests_properties(packaged_other_window_rtl_${scenario} PROPERTIES TIMEOUT 180)
endforeach()
