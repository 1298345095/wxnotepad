add_gui_program(other_window_rtl tests/other_window_rtl.cpp app_shell)
add_dependencies(other_window_rtl wxnotepad_catalogs)
add_test(NAME original_other_window_rtl COMMAND other_window_rtl)
set_tests_properties(original_other_window_rtl PROPERTIES TIMEOUT 60)
foreach(language 2052 1028)
    add_test(NAME original_other_window_rtl_${language} COMMAND other_window_rtl ${language})
    set_tests_properties(original_other_window_rtl_${language} PROPERTIES TIMEOUT 60)
endforeach()
if(NOT WIN32)
    add_test(NAME original_other_window_rtl_scale2 COMMAND other_window_rtl)
    set_tests_properties(original_other_window_rtl_scale2 PROPERTIES TIMEOUT 60
        ENVIRONMENT "GDK_SCALE=2;GDK_DPI_SCALE=1")
endif()

foreach(scenario IN ITEMS lifecycle localized)
    add_test(NAME packaged_other_window_rtl_${scenario}
        COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/other_window_rtl_process.py" "$<TARGET_FILE:wxnotepad>"
            --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/other-window-rtl-${scenario}"
            --scenario "${scenario}")
    set_tests_properties(packaged_other_window_rtl_${scenario} PROPERTIES TIMEOUT 180)
endforeach()

if(NOT WIN32)
    add_gui_program(editor_rtl_pango tests/editor_rtl_pango.cpp app_shell)
    add_dependencies(editor_rtl_pango wxnotepad_catalogs)
    add_test(NAME editor_rtl_pango COMMAND editor_rtl_pango)
    set_tests_properties(editor_rtl_pango PROPERTIES TIMEOUT 60)
    add_test(NAME editor_rtl_pango_settings COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_pango_settings.py" "$<TARGET_FILE:editor_rtl_pango>")
    set_tests_properties(editor_rtl_pango_settings PROPERTIES TIMEOUT 60)
    foreach(scenario IN ITEMS arabic tabs clusters styled wrap horizontal-scroll nul compatibility)
        string(REPLACE "-" "_" test_suffix "${scenario}")
        add_test(NAME editor_rtl_pango_${test_suffix} COMMAND editor_rtl_pango --${scenario})
        set_tests_properties(editor_rtl_pango_${test_suffix} PROPERTIES TIMEOUT 60)
    endforeach()

    add_test(NAME packaged_editor_rtl_lifecycle
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_lifecycle.py"
            "$<TARGET_FILE:wxnotepad>" --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-lifecycle")
    set_tests_properties(packaged_editor_rtl_lifecycle PROPERTIES TIMEOUT 180)
endif()

if(WIN32)
    add_executable(editor_rtl_dwrite tests/reference_capture/editor_rtl_dwrite.cpp)
    target_link_libraries(editor_rtl_dwrite PRIVATE dwrite gdi32)
    if(MSVC)
        target_compile_options(editor_rtl_dwrite PRIVATE /utf-8)
    endif()
    add_test(NAME packaged_editor_rtl_startup
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_startup.py"
            "$<TARGET_FILE:wxnotepad>" --reference "$<TARGET_FILE:editor_rtl_dwrite>"
            --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-startup")
    set_tests_properties(packaged_editor_rtl_startup PROPERTIES TIMEOUT 90)

    add_test(NAME packaged_editor_rtl_gdi_restore_entry
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_gdi.py"
            "$<TARGET_FILE:wxnotepad>" --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-gdi-entry")
    set_tests_properties(packaged_editor_rtl_gdi_restore_entry PROPERTIES TIMEOUT 90)

    add_executable(editor_rtl_gdi tests/reference_capture/editor_rtl_gdi.cpp)
    target_link_libraries(editor_rtl_gdi PRIVATE user32 gdi32)
    target_compile_definitions(editor_rtl_gdi PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    if(MSVC)
        target_compile_options(editor_rtl_gdi PRIVATE /utf-8)
    endif()
    add_test(NAME packaged_editor_rtl_gdi_geometry
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_gdi_geometry.py"
            "$<TARGET_FILE:wxnotepad>" --reference "$<TARGET_FILE:editor_rtl_gdi>"
            --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-gdi-geometry")
    set_tests_properties(packaged_editor_rtl_gdi_geometry PROPERTIES TIMEOUT 90)

    add_test(NAME packaged_editor_rtl_runtime_preferences
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_runtime_preferences.py"
            "$<TARGET_FILE:wxnotepad>" --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-runtime-preferences")
    set_tests_properties(packaged_editor_rtl_runtime_preferences PROPERTIES TIMEOUT 90)

    add_test(NAME packaged_editor_rtl_saved_preferences
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_saved_preferences.py"
            "$<TARGET_FILE:wxnotepad>" --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-saved-preferences")
    set_tests_properties(packaged_editor_rtl_saved_preferences PROPERTIES TIMEOUT 90)

    add_test(NAME packaged_editor_rtl_dwrite_modes
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_dwrite_modes.py"
            "$<TARGET_FILE:wxnotepad>" --reference "$<TARGET_FILE:editor_rtl_dwrite>"
            --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-dwrite-modes")
    set_tests_properties(packaged_editor_rtl_dwrite_modes PROPERTIES TIMEOUT 90)
endif()

add_gui_program(syntax_dialog_content tests/syntax_dialog_content.cpp app_shell)
add_dependencies(syntax_dialog_content wxnotepad_catalogs)
foreach(scene customize chooser interaction)
    foreach(language 1033 2052 1028)
        add_test(NAME native_syntax_dialog_${scene}_${language} COMMAND syntax_dialog_content)
        set_tests_properties(native_syntax_dialog_${scene}_${language} PROPERTIES TIMEOUT 30
            ENVIRONMENT "WXNOTEPAD_DIALOG_SCENE=${scene};WXNOTEPAD_DIALOG_LANGUAGE=${language}")
    endforeach()
endforeach()

if(WIN32)
    add_gui_program(editor_rtl_ime_lifecycle tests/editor_rtl_ime_lifecycle.cpp app_shell)
    add_dependencies(editor_rtl_ime_lifecycle wxnotepad_catalogs)
    foreach(technology 0 1)
        foreach(inline_mode 0 1)
            add_test(NAME windows_editor_rtl_ime_lifecycle_${technology}_${inline_mode}
                COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor_rtl_ime_lifecycle.py"
                    "$<TARGET_FILE:editor_rtl_ime_lifecycle>" --technology ${technology} --inline-mode ${inline_mode}
                    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-ime-${technology}-${inline_mode}")
            set_tests_properties(windows_editor_rtl_ime_lifecycle_${technology}_${inline_mode} PROPERTIES
                TIMEOUT 90 SKIP_RETURN_CODE 77)
        endforeach()
    endforeach()
endif()

add_gui_program(syntax_dialog_buttons tests/syntax_dialog_buttons.cpp app_shell)
add_dependencies(syntax_dialog_buttons wxnotepad_catalogs)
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

add_executable(window_request_test tests/window_request.cpp)
target_link_libraries(window_request_test PRIVATE app_shell)
add_test(NAME window_request_wire_format COMMAND window_request_test)

add_gui_program(undo_selection_boundary tests/undo_selection_boundary.cpp app_shell)
add_test(NAME native_undo_selection_command_boundary COMMAND undo_selection_boundary)
set_tests_properties(native_undo_selection_command_boundary PROPERTIES TIMEOUT 30)
