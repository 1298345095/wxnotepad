if(NOT WIN32)
    add_test(NAME packaged_editor_rtl_lifecycle
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${PROJECT_SOURCE_DIR}/tests/editor_rtl_lifecycle.py"
            "$<TARGET_FILE:wxnotepad>" --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-lifecycle")
    set_tests_properties(packaged_editor_rtl_lifecycle PROPERTIES TIMEOUT 180)
endif()
