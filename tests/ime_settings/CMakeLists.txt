foreach(language 1033 2052 1028)
    add_test(NAME native_ime_settings_${language} COMMAND "$<TARGET_FILE:ime_settings>" 1 toggle exit ${language})
    set_tests_properties(native_ime_settings_${language} PROPERTIES TIMEOUT 30
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()
if(WIN32)
    foreach(language en zh_CN zh_TW)
        add_test(NAME native_ime_settings_lifecycle_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${PROJECT_SOURCE_DIR}/tests/ime_settings_process.py" "$<TARGET_FILE:wxnotepad>" --language ${language})
        set_tests_properties(native_ime_settings_lifecycle_${language} PROPERTIES TIMEOUT 90
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    endforeach()
    foreach(technology 0 1)
        foreach(inline_mode 0 1)
            add_test(NAME windows_ime_interaction_${technology}_${inline_mode}
                COMMAND "$<TARGET_FILE:ime_interaction>" ${technology} ${inline_mode})
            set_tests_properties(windows_ime_interaction_${technology}_${inline_mode} PROPERTIES
                TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
        endforeach()
    endforeach()
endif()
