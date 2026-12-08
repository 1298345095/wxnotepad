foreach(scene customize chooser interaction)
    foreach(language 1033 2052 1028)
        add_test(NAME native_syntax_dialog_${scene}_${language} COMMAND syntax_dialog_content)
        set_tests_properties(native_syntax_dialog_${scene}_${language} PROPERTIES TIMEOUT 30
            ENVIRONMENT "WXNOTEPAD_DIALOG_SCENE=${scene};WXNOTEPAD_DIALOG_LANGUAGE=${language}")
    endforeach()
endforeach()
