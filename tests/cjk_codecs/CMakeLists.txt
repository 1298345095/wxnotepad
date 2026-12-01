# A final subdirectory preserves existing parent and child test positions.
add_test(NAME original_mac_cjk_codecs COMMAND mac_cjk_codec)
set_tests_properties(original_mac_cjk_codecs PROPERTIES TIMEOUT 30)
add_test(NAME original_mac_cjk_encoding COMMAND mac_cjk_encoding)
set_tests_properties(original_mac_cjk_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_mac_cjk_native_keys COMMAND mac_cjk_encoding)
set_tests_properties(original_mac_cjk_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_mac_cjk_localized_${language} COMMAND mac_cjk_encoding)
    set_tests_properties(original_mac_cjk_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()
add_test(NAME original_mac_cjk_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/mac_cjk_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-cjk-process")
set_tests_properties(original_mac_cjk_process PROPERTIES TIMEOUT 90)
add_test(NAME original_mac_cjk_current_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/mac_cjk_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --current
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-cjk-current-process")
set_tests_properties(original_mac_cjk_current_process PROPERTIES TIMEOUT 90)

set_tests_properties(original_mac_cjk_codecs original_mac_cjk_encoding original_mac_cjk_native_keys
    original_mac_cjk_localized_2052 original_mac_cjk_localized_1028
    original_mac_cjk_process original_mac_cjk_current_process
    PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
