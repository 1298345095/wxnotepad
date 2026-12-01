add_test(NAME original_utf7_hz_codec COMMAND utf7_hz_codec)
set_tests_properties(original_utf7_hz_codec PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_utf7_hz_encoding COMMAND utf7_hz_encoding)
set_tests_properties(original_utf7_hz_encoding PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_utf7_hz_native_keys COMMAND utf7_hz_encoding)
set_tests_properties(original_utf7_hz_native_keys PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    ENVIRONMENT "WXNOTEPAD_UTF7_HZ_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_utf7_hz_localized_${language} COMMAND utf7_hz_encoding)
    set_tests_properties(original_utf7_hz_localized_${language} PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
        ENVIRONMENT "WXNOTEPAD_UTF7_HZ_LANGUAGE=${language}")
endforeach()
foreach(direction source current)
    set(utf7_hz_direction)
    if(direction STREQUAL current)
        set(utf7_hz_direction --current)
    endif()
    add_test(NAME original_utf7_hz_${direction}_process COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/utf7_hz_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${utf7_hz_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/utf7-hz-${direction}-process")
    set_tests_properties(original_utf7_hz_${direction}_process PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()
