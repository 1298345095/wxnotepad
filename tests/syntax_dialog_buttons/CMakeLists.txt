foreach(language 1033 2052 1028)
    add_test(NAME native_syntax_dialog_buttons_${language} COMMAND syntax_dialog_buttons)
    set_tests_properties(native_syntax_dialog_buttons_${language} PROPERTIES TIMEOUT 30
        ENVIRONMENT "WXNOTEPAD_DIALOG_LANGUAGE=${language}")
    if(NOT WIN32)
        add_test(NAME native_syntax_dialog_buttons_scale2_${language} COMMAND syntax_dialog_buttons)
        set_tests_properties(native_syntax_dialog_buttons_scale2_${language} PROPERTIES TIMEOUT 30
            ENVIRONMENT "WXNOTEPAD_DIALOG_LANGUAGE=${language};GDK_SCALE=2;GDK_DPI_SCALE=1")
    endif()
endforeach()
