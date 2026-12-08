if(WIN32)
    add_test(NAME startup_notepad_replacement_print_pt_missing
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/startup_printing_process.py"
            "$<TARGET_FILE:wxnotepad>" "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/pt-missing"
            --case pt-missing --unique-evidence)
    set_tests_properties(startup_notepad_replacement_print_pt_missing PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
    add_test(NAME startup_notepad_replacement_print_pt_unknown
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/startup_printing_process.py"
            "$<TARGET_FILE:wxnotepad>" "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/pt-unknown"
            --case pt-unknown --unique-evidence)
    set_tests_properties(startup_notepad_replacement_print_pt_unknown PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
    add_test(NAME startup_notepad_replacement_print_missing_file
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/startup_printing_process.py"
            "$<TARGET_FILE:wxnotepad>" "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/file-missing"
            --case file-missing --unique-evidence)
    set_tests_properties(startup_notepad_replacement_print_missing_file PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
    foreach(case IN ITEMS pt-three-empty pt-five p-missing read-failure)
        string(REPLACE "-" "_" test_suffix "${case}")
        add_test(NAME startup_notepad_replacement_print_${test_suffix}
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/startup_printing_process.py"
                "$<TARGET_FILE:wxnotepad>" "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/${case}"
                --case "${case}" --unique-evidence)
        set_tests_properties(startup_notepad_replacement_print_${test_suffix} PROPERTIES TIMEOUT 60
            ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
    endforeach()
    foreach(language IN ITEMS 2052 1028)
        foreach(case IN ITEMS pt-missing pt-unknown)
            string(REPLACE "-" "_" test_suffix "${case}")
            add_test(NAME startup_notepad_replacement_print_${test_suffix}_${language}
                COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/startup_printing_process.py"
                    "$<TARGET_FILE:wxnotepad>" "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/${case}-${language}"
                    --case "${case}" --language "${language}" --unique-evidence)
            set_tests_properties(startup_notepad_replacement_print_${test_suffix}_${language} PROPERTIES TIMEOUT 60
                ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
        endforeach()
    endforeach()
endif()
