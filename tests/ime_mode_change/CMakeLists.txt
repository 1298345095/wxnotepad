foreach(technology 0 1)
    foreach(inline_mode 0 1)
        add_test(NAME windows_ime_mode_change_${technology}_${inline_mode}
            COMMAND "$<TARGET_FILE:ime_mode_change>" ${technology} ${inline_mode} 1033)
        set_tests_properties(windows_ime_mode_change_${technology}_${inline_mode} PROPERTIES
            TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    endforeach()
endforeach()
foreach(language 2052 1028)
    add_test(NAME windows_ime_mode_change_${language} COMMAND "$<TARGET_FILE:ime_mode_change>" 0 1 ${language})
    set_tests_properties(windows_ime_mode_change_${language} PROPERTIES
        TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()
