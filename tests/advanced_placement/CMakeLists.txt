foreach(scenario IN ITEMS matrix lifecycle localized)
    if(scenario STREQUAL "localized")
        set(languages 2052 1028)
    else()
        set(languages 1033)
    endif()
    foreach(language IN LISTS languages)
        add_test(NAME original_advanced_placement_${scenario}_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_SOURCE_DIR}/tests/advanced_placement_process.py" "$<TARGET_FILE:wxnotepad>"
            --scenario "${scenario}" --language "${language}")
        set_tests_properties(original_advanced_placement_${scenario}_${language} PROPERTIES TIMEOUT 120)
    endforeach()
endforeach()

add_test(NAME original_advanced_placement_displays COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_SOURCE_DIR}/tests/advanced_placement_process.py" "$<TARGET_FILE:wxnotepad>" --scenario displays)
set_tests_properties(original_advanced_placement_displays PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
