add_editor_test(syntax_java_languages original_java_csharp_kotlin_schemes 120)
set(java_language_references
    "JAVA_LANGUAGES_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/java_languages_reference.tsv\""
    "JAVA_OPERATIONS_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/java_operations_reference.tsv\"")
target_compile_definitions(syntax_java_languages PRIVATE ${java_language_references})
if(WIN32)
    add_test(NAME original_java_csharp_kotlin_dpi96 COMMAND syntax_java_languages)
    set_tests_properties(original_java_csharp_kotlin_dpi96 PROPERTIES TIMEOUT 120 ENVIRONMENT "WXNOTEPAD_JAVA_DPI96=1")
    add_gui_program(directwrite_java_languages tests/syntax_java_languages.cpp app_shell)
    target_compile_definitions(directwrite_java_languages PRIVATE WXNOTEPAD_TEST_DIRECTWRITE ${java_language_references})
    add_test(NAME original_java_csharp_kotlin_directwrite COMMAND directwrite_java_languages)
    set_tests_properties(original_java_csharp_kotlin_directwrite PROPERTIES TIMEOUT 120)
    add_test(NAME original_java_csharp_kotlin_directwrite_dpi96 COMMAND directwrite_java_languages)
    set_tests_properties(original_java_csharp_kotlin_directwrite_dpi96 PROPERTIES TIMEOUT 120
        ENVIRONMENT "WXNOTEPAD_JAVA_DPI96=1")
else()
    add_test(NAME original_java_csharp_kotlin_scale2 COMMAND syntax_java_languages)
    set_tests_properties(original_java_csharp_kotlin_scale2 PROPERTIES TIMEOUT 120 ENVIRONMENT "GDK_SCALE=2;GDK_DPI_SCALE=1")
endif()
add_test(NAME original_java_csharp_kotlin_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/java_languages_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/java-languages-process")
set_tests_properties(original_java_csharp_kotlin_process PROPERTIES TIMEOUT 180)

add_test(NAME original_scheme_base_filter_reachability COMMAND syntax_save)
set_tests_properties(original_scheme_base_filter_reachability PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_BASE_FILTER_REACHABILITY=1")

add_editor_test(scheme_chooser original_scheme_chooser 90)
add_editor_test(scheme_filters original_scheme_file_filters 90)
add_dependencies(scheme_chooser wxnotepad_catalogs)
foreach(language 1033 2052 1028)
    add_test(NAME original_scheme_layout_${language} COMMAND scheme_chooser)
    set_tests_properties(original_scheme_layout_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SCHEME_LAYOUT_LANGUAGE=${language}")
endforeach()
foreach(identity 32 54 5 197 196)
    add_test(NAME original_scheme_settings_lifecycle_${identity} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/scheme_selection_process.py" "$<TARGET_FILE:wxnotepad>"
        --default-scheme ${identity})
    set_tests_properties(original_scheme_settings_lifecycle_${identity} PROPERTIES TIMEOUT 90)
endforeach()

add_editor_test(syntax_css_sql original_css_sql_schemes 90)
target_compile_definitions(syntax_css_sql PRIVATE
    "CSS_SQL_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/css_sql_reference.tsv\""
    "CSS_SQL_COMPLETION_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/css_sql_completion_reference.tsv\""
    "CSS_SQL_TYPING_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/css_sql_typing_reference.tsv\"")
foreach(language IN ITEMS en zh_CN zh_TW)
    add_test(NAME original_css_sql_process_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/css_sql_process.py" "$<TARGET_FILE:wxnotepad>" --language "${language}")
    set_tests_properties(original_css_sql_process_${language} PROPERTIES TIMEOUT 120)
endforeach()

add_executable(diagnostic_print tests/diagnostic_print.cpp tests/completion_allocation_fault.cpp)
target_include_directories(diagnostic_print PRIVATE src)
if(MSVC)
    target_compile_options(diagnostic_print PRIVATE /utf-8)
endif()
add_test(NAME native_print_failure_handling COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/diagnostic_print_process.py" "$<TARGET_FILE:diagnostic_print>")
set_tests_properties(native_print_failure_handling PROPERTIES TIMEOUT 30)

add_executable(diagnostic_assert tests/diagnostic_assert.cpp)
target_include_directories(diagnostic_assert PRIVATE src/editor/platform
    "${NOTEPAD4_SOURCE}/scintilla/src" "${NOTEPAD4_SOURCE}/scintilla/lexlib")
target_link_libraries(diagnostic_assert PRIVATE editor_runtime)
add_test(NAME native_assert_output_failure COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/diagnostic_assert_process.py" "$<TARGET_FILE:diagnostic_assert>")
set_tests_properties(native_assert_output_failure PROPERTIES TIMEOUT 30)

add_editor_test(style_themes original_style_themes 60)
add_test(NAME original_style_theme_profiles COMMAND style_themes profiles)
set_tests_properties(original_style_theme_profiles PROPERTIES TIMEOUT 60)
if(WIN32)
    add_test(NAME original_style_themes_gdi COMMAND style_themes)
    set_tests_properties(original_style_themes_gdi PROPERTIES TIMEOUT 60 ENVIRONMENT "WXNOTEPAD_THEME_GDI=1")
endif()

add_editor_test(syntax_script_languages original_batch_powershell_autohotkey_schemes 90)
set(script_language_references
    "SCRIPT_LANGUAGES_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/script_languages_reference.tsv\""
    "SCRIPT_OPERATIONS_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/script_operations_reference.tsv\"")
target_compile_definitions(syntax_script_languages PRIVATE ${script_language_references})
if(WIN32)
    add_test(NAME original_batch_powershell_autohotkey_dpi96 COMMAND syntax_script_languages)
    set_tests_properties(original_batch_powershell_autohotkey_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SCRIPTS_DPI96=1")
    add_gui_program(directwrite_script_languages tests/syntax_script_languages.cpp app_shell)
    target_compile_definitions(directwrite_script_languages PRIVATE WXNOTEPAD_TEST_DIRECTWRITE ${script_language_references})
    add_test(NAME original_batch_powershell_autohotkey_directwrite COMMAND directwrite_script_languages)
    set_tests_properties(original_batch_powershell_autohotkey_directwrite PROPERTIES TIMEOUT 90)
    add_test(NAME original_batch_powershell_autohotkey_directwrite_dpi96 COMMAND directwrite_script_languages)
    set_tests_properties(original_batch_powershell_autohotkey_directwrite_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SCRIPTS_DPI96=1")
else()
    add_test(NAME original_batch_powershell_autohotkey_scale2 COMMAND syntax_script_languages)
    set_tests_properties(original_batch_powershell_autohotkey_scale2 PROPERTIES TIMEOUT 90
        ENVIRONMENT "GDK_SCALE=2;GDK_DPI_SCALE=1")
endif()
add_test(NAME original_batch_powershell_autohotkey_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/script_languages_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/script-languages-process")
set_tests_properties(original_batch_powershell_autohotkey_process PROPERTIES TIMEOUT 180)

add_test(NAME packaged_style_theme_lifecycle COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/style_theme_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/style-theme-portable"
    --scenario portable)
set_tests_properties(packaged_style_theme_lifecycle PROPERTIES TIMEOUT 180)
if(UNIX AND NOT APPLE)
    add_test(NAME packaged_style_theme_installed COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/style_theme_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/style-theme-installed"
        --scenario installed)
    set_tests_properties(packaged_style_theme_installed PROPERTIES TIMEOUT 180)
endif()

add_editor_test(style_customization original_style_customization 90)
add_dependencies(style_customization wxnotepad_catalogs)
foreach(language IN ITEMS 1033 2052 1028)
    add_test(NAME original_style_customization_layout_${language} COMMAND style_customization)
    set_tests_properties(original_style_customization_layout_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_CUSTOMIZE_LANGUAGE=${language}")
endforeach()
if(WIN32)
    add_test(NAME original_style_customization_gdi COMMAND style_customization)
    set_tests_properties(original_style_customization_gdi PROPERTIES TIMEOUT 90 ENVIRONMENT "WXNOTEPAD_CUSTOMIZE_GDI=1")
endif()
