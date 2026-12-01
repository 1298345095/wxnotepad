add_test(NAME original_hangul_transliteration COMMAND hangul_transliteration)
set_tests_properties(original_hangul_transliteration PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")

add_test(NAME original_hangul_transliteration_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/hangul_transliteration_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/hangul-process")
set_tests_properties(original_hangul_transliteration_process PROPERTIES TIMEOUT 90
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
