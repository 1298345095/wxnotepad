if(NOT WIN32)
    add_gui_program(editor_rtl_pango "${PROJECT_SOURCE_DIR}/tests/editor_rtl_pango.cpp" app_shell)
    add_dependencies(editor_rtl_pango wxnotepad_catalogs)
    add_test(NAME editor_rtl_pango COMMAND editor_rtl_pango)
    set_tests_properties(editor_rtl_pango PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    add_test(NAME editor_rtl_pango_settings COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/editor_rtl_pango_settings.py" "$<TARGET_FILE:editor_rtl_pango>")
    set_tests_properties(editor_rtl_pango_settings PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
