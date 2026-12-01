add_test(NAME original_latin_transliteration COMMAND latin_transliteration)
set_tests_properties(original_latin_transliteration PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
foreach(language 2052 1028)
    add_test(NAME original_latin_transliteration_localized_${language} COMMAND latin_transliteration)
    set_tests_properties(original_latin_transliteration_localized_${language} PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}" ENVIRONMENT "WXNOTEPAD_LATIN_LANGUAGE=${language}")
endforeach()
