if(WIN32)
    add_test(NAME original_system_integration_dialog COMMAND system_integration)
    set_tests_properties(original_system_integration_dialog PROPERTIES TIMEOUT 30)
endif()

if(WIN32)
    foreach(language IN ITEMS 1033 2052 1028)
        add_test(NAME original_system_integration_cancel_${language}
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/system_integration_process.py"
                "$<TARGET_FILE:wxnotepad>" "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/system-integration/${language}"
                cancel --language ${language} --unique-evidence)
        set_tests_properties(original_system_integration_cancel_${language} PROPERTIES TIMEOUT 60
            ENVIRONMENT "WXNOTEPAD_INTEGRATION_TEST_VM=1")
    endforeach()
    add_test(NAME original_notepad_replacement_open
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/notepad_replacement_process.py"
            "$<TARGET_FILE:wxnotepad>")
    set_tests_properties(original_notepad_replacement_open PROPERTIES TIMEOUT 60)
endif()

if(WIN32)
    foreach(verb IN ITEMS p pt)
        add_test(NAME original_notepad_replacement_print_${verb}_unavailable
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/notepad_replacement_process.py"
                "$<TARGET_FILE:wxnotepad>" /${verb})
        set_tests_properties(original_notepad_replacement_print_${verb}_unavailable PROPERTIES TIMEOUT 30)
    endforeach()
endif()
