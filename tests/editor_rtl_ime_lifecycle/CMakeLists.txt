if(WIN32)
    foreach(technology 0 1)
        foreach(inline_mode 0 1)
            add_test(NAME windows_editor_rtl_ime_lifecycle_${technology}_${inline_mode}
                COMMAND "${Python3_EXECUTABLE}" -X utf8 "${PROJECT_SOURCE_DIR}/tests/editor_rtl_ime_lifecycle.py"
                    "$<TARGET_FILE:editor_rtl_ime_lifecycle>" --technology ${technology} --inline-mode ${inline_mode}
                    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-ime-${technology}-${inline_mode}")
            set_tests_properties(windows_editor_rtl_ime_lifecycle_${technology}_${inline_mode} PROPERTIES
                TIMEOUT 90 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
        endforeach()
    endforeach()
endif()
