# Append to retain existing runner partitions and test order.
if(UNIX AND NOT APPLE)
    add_test(NAME native_clipboard_peer_readiness COMMAND clipboard_smoke)
    set_tests_properties(native_clipboard_peer_readiness PROPERTIES TIMEOUT 30
        ENVIRONMENT "WXNOTEPAD_CLIPBOARD_SHAPES=readiness;WXNOTEPAD_CLIPBOARD_DEFER_PEER_RENDER=1;WXNOTEPAD_CLIPBOARD_DEFER_PEER_FOCUS_CLAIM=1")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_executable(bit_intrinsics tests/bit_intrinsics.cpp)
    target_include_directories(bit_intrinsics PRIVATE src)
    add_test(NAME original_32bit_bit_intrinsics COMMAND bit_intrinsics)
    add_executable(steady_stopwatch tests/steady_stopwatch.cpp)
    target_link_options(steady_stopwatch PRIVATE -Wl,--wrap=clock_gettime -Wl,--wrap=gettimeofday)
    add_test(NAME native_monotonic_wait_clock COMMAND steady_stopwatch)
    set_tests_properties(native_monotonic_wait_clock PROPERTIES TIMEOUT 30)
endif()
if(UNIX AND NOT APPLE)
    add_test(NAME native_file_accept_retry COMMAND syntax_markup)
    set_tests_properties(native_file_accept_retry PROPERTIES TIMEOUT 30
        ENVIRONMENT "WXNOTEPAD_TEST_BLOCK_FILE_ACCEPT=1")
    add_test(NAME native_file_selection_retry COMMAND western_encoding)
    set_tests_properties(native_file_selection_retry PROPERTIES TIMEOUT 30
        ENVIRONMENT "WXNOTEPAD_TEST_LOSE_FILE_SELECTION=1;WXNOTEPAD_WESTERN_NATIVE_KEYS=1")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.27")
        set_tests_properties(native_file_accept_retry native_file_selection_retry PROPERTIES
            TIMEOUT_SIGNAL_NAME SIGQUIT TIMEOUT_SIGNAL_GRACE_PERIOD 5)
    endif()
endif()
# Append native renderer checks to retain existing runner partitions.
if(WIN32)
    add_gui_program(native_directwrite tests/native_directwrite.cpp app_shell)
    target_include_directories(native_directwrite PRIVATE src/editor/platform
        "${NOTEPAD4_SOURCE}/scintilla/win32" "${NOTEPAD4_SOURCE}/scintilla/src"
        "${NOTEPAD4_SOURCE}/scintilla/lexlib")
    target_compile_definitions(native_directwrite PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
    add_test(NAME native_directwrite_original_metrics_and_raster COMMAND native_directwrite)
    # The oracle requires unmodified native DWrite parameters; MacType honors
    # this process-local exclusion, without changing the user's desktop profile.
    set_tests_properties(native_directwrite_original_metrics_and_raster PROPERTIES TIMEOUT 90
        ENVIRONMENT "MACTYPE_FORCE_EXCLUDE=1")
    # Replace only the OS contrast query in this test's copy of the production
    # adapter. Native targets/fonts/raster and the pinned oracle remain real.
    add_gui_program(native_directwrite_contrast tests/native_directwrite.cpp app_shell)
    target_sources(native_directwrite_contrast PRIVATE tests/directwrite_contrast_surface.cpp)
    target_include_directories(native_directwrite_contrast PRIVATE src/editor/platform
        "${NOTEPAD4_SOURCE}/scintilla/win32" "${NOTEPAD4_SOURCE}/scintilla/src"
        "${NOTEPAD4_SOURCE}/scintilla/lexlib" "${directwrite_generated}")
    target_compile_definitions(native_directwrite_contrast PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00
        WXNOTEPAD_TEST_CLEARTYPE_CONTRAST)
    add_test(NAME native_directwrite_original_custom_contrast COMMAND native_directwrite_contrast)
    set_tests_properties(native_directwrite_original_custom_contrast PROPERTIES TIMEOUT 90
        ENVIRONMENT "MACTYPE_FORCE_EXCLUDE=1")

    foreach(probe wrap_resize caret_appearance auto_insertion automatic_completion completion_popup
                  unicode_controls color_calltip)
        add_gui_program(directwrite_${probe} tests/${probe}.cpp app_shell)
        target_compile_definitions(directwrite_${probe} PRIVATE WXNOTEPAD_TEST_DIRECTWRITE)
    endforeach()
    add_test(NAME native_directwrite_wrapped_resize COMMAND directwrite_wrap_resize)
    set_tests_properties(native_directwrite_wrapped_resize PROPERTIES TIMEOUT 120)
    add_test(NAME native_directwrite_caret_appearance COMMAND directwrite_caret_appearance)
    set_tests_properties(native_directwrite_caret_appearance PROPERTIES TIMEOUT 60)
    add_test(NAME native_directwrite_caret_dpi96 COMMAND directwrite_caret_appearance)
    set_tests_properties(native_directwrite_caret_dpi96 PROPERTIES TIMEOUT 60 ENVIRONMENT "WXNOTEPAD_CARET_DPI96=1")
    add_test(NAME native_directwrite_unicode_controls COMMAND directwrite_unicode_controls)
    set_tests_properties(native_directwrite_unicode_controls PROPERTIES TIMEOUT 60)
    add_test(NAME native_directwrite_unicode_controls_dpi96 COMMAND directwrite_unicode_controls)
    set_tests_properties(native_directwrite_unicode_controls_dpi96 PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_UNICODE_DPI96=1")
    add_test(NAME native_directwrite_auto_insertion COMMAND directwrite_auto_insertion)
    set_tests_properties(native_directwrite_auto_insertion PROPERTIES TIMEOUT 90)
    add_test(NAME native_directwrite_automatic_completion COMMAND directwrite_automatic_completion)
    set_tests_properties(native_directwrite_automatic_completion PROPERTIES TIMEOUT 120)
    add_test(NAME native_directwrite_completion_popup COMMAND directwrite_completion_popup)
    set_tests_properties(native_directwrite_completion_popup PROPERTIES TIMEOUT 60)
    add_test(NAME native_directwrite_color_calltip COMMAND directwrite_color_calltip)
    set_tests_properties(native_directwrite_color_calltip PROPERTIES TIMEOUT 90)
    add_gui_program(native_gdi_resize_viewport tests/native_resize_viewport.cpp app_shell)
    target_compile_definitions(native_gdi_resize_viewport PRIVATE WXNOTEPAD_TEST_GDI)
    add_test(NAME native_gdi_original_resize_viewport COMMAND native_gdi_resize_viewport)
    set_tests_properties(native_gdi_original_resize_viewport PROPERTIES TIMEOUT 120)
    add_gui_program(native_resize_viewport tests/native_resize_viewport.cpp app_shell)
    add_test(NAME native_directwrite_original_resize_viewport COMMAND native_resize_viewport)
    set_tests_properties(native_directwrite_original_resize_viewport PROPERTIES TIMEOUT 120)
    add_gui_program(native_renderer tests/native_renderer.cpp editor_runtime)
    add_test(NAME native_renderer_commands COMMAND native_renderer)
    set_tests_properties(native_renderer_commands PROPERTIES TIMEOUT 60)
endif()

add_editor_test(default_fonts original_default_fonts 60)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.27")
    # Preserve the original 60-second guard and retain a stack through the core collector.
    set_tests_properties(original_default_fonts PROPERTIES
        TIMEOUT_SIGNAL_NAME SIGQUIT TIMEOUT_SIGNAL_GRACE_PERIOD 5)
endif()
if(WIN32)
    target_link_libraries(default_fonts PRIVATE imm32)
    add_test(NAME original_default_fonts_gdi COMMAND default_fonts)
    set_tests_properties(original_default_fonts_gdi PROPERTIES TIMEOUT 60 ENVIRONMENT "WXNOTEPAD_DEFAULT_FONTS_GDI=1")
endif()
add_test(NAME original_default_fonts_lifecycle COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/default_fonts_process.py" "$<TARGET_FILE:default_fonts>")
set_tests_properties(original_default_fonts_lifecycle PROPERTIES TIMEOUT 180)
add_editor_test(rendering_settings original_rendering_settings_menu 60)
if(WIN32)
    target_link_libraries(rendering_settings PRIVATE imm32)
endif()
add_test(NAME original_rendering_settings_lifecycle COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/rendering_settings_process.py" "$<TARGET_FILE:rendering_settings>")
set_tests_properties(original_rendering_settings_lifecycle PROPERTIES TIMEOUT 120)

# Append to preserve existing runner partitions and test order.
add_editor_test(completion_allocation native_completion_allocation_failures 60)
target_sources(completion_allocation PRIVATE tests/completion_allocation_fault.cpp)
target_include_directories(completion_allocation PRIVATE src/editor/platform)

add_editor_test(surface_initialization native_surface_initialization_failures 60)
target_sources(surface_initialization PRIVATE tests/completion_allocation_fault.cpp)
target_include_directories(surface_initialization PRIVATE src/editor/platform
    "${NOTEPAD4_SOURCE}/scintilla/src" "${NOTEPAD4_SOURCE}/scintilla/lexlib")

add_executable(parallel_surface_failure tests/parallel_surface_failure.cpp)
target_include_directories(parallel_surface_failure PRIVATE src)
target_link_libraries(parallel_surface_failure PRIVATE Threads::Threads)
target_compile_definitions(parallel_surface_failure PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
add_test(NAME native_parallel_surface_failures COMMAND parallel_surface_failure)
set_tests_properties(native_parallel_surface_failures PROPERTIES TIMEOUT 20)

add_executable(completion_candidates tests/completion_candidates.cpp src/editor/completion_candidates.cpp
    tests/completion_allocation_fault.cpp)
target_include_directories(completion_candidates PRIVATE src)
add_test(NAME completion_candidate_contract COMMAND completion_candidates)
set_tests_properties(completion_candidate_contract PROPERTIES TIMEOUT 20)

add_editor_test(fold_ellipsis original_boxed_fold_ellipsis 90)
if(WIN32)
    add_test(NAME original_boxed_fold_ellipsis_dpi96 COMMAND fold_ellipsis)
    set_tests_properties(original_boxed_fold_ellipsis_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_FOLDING_DPI96=1")
else()
    add_test(NAME original_boxed_fold_ellipsis_hidpi COMMAND fold_ellipsis)
    set_tests_properties(original_boxed_fold_ellipsis_hidpi PROPERTIES TIMEOUT 90 ENVIRONMENT "GDK_SCALE=2")
endif()

add_editor_test(bar_visibility original_bar_visibility 60)
add_editor_test(observer_acknowledgement native_observer_unchanged_acknowledgement 45)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.27")
    # Fail at the original 45-second guard; allow the core collector to retain the native hang stack.
    set_tests_properties(native_observer_unchanged_acknowledgement PROPERTIES
        TIMEOUT_SIGNAL_NAME SIGQUIT TIMEOUT_SIGNAL_GRACE_PERIOD 5)
endif()
add_editor_test(file_change_monitor native_file_watcher_lifetime 30)
add_test(NAME original_bar_visibility_lifecycle COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bar_visibility_process.py" "$<TARGET_FILE:bar_visibility>")
set_tests_properties(original_bar_visibility_lifecycle PROPERTIES TIMEOUT 120)
if(WIN32)
    add_test(NAME original_hidden_menu_cleanup COMMAND bar_visibility --cleanup)
    set_tests_properties(original_hidden_menu_cleanup PROPERTIES TIMEOUT 15)
endif()

if(WIN32)
    add_editor_test(native_byte_allocation native_byte_allocation_failures 60)
    target_sources(native_byte_allocation PRIVATE tests/completion_allocation_fault.cpp)
    set_tests_properties(native_byte_allocation_failures PROPERTIES SKIP_RETURN_CODE 77)
    add_editor_test(native_byte_load native_byte_load_roundtrip 60)
    target_include_directories(native_byte_load PRIVATE src/editor/platform
        "${NOTEPAD4_SOURCE}/scintilla/src" "${NOTEPAD4_SOURCE}/scintilla/lexlib")
    set_tests_properties(native_byte_load_roundtrip PROPERTIES SKIP_RETURN_CODE 77)
endif()
if(WIN32)
    add_gui_program(native_byte_information tests/native_byte_information.cpp app_shell)
    add_test(NAME native_invalid_byte_character_information COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/windows_hang_monitor.py"
        --dump-directory "${CMAKE_CURRENT_SOURCE_DIR}/.ci/reports/windows-dumps"
        -- "$<TARGET_FILE:native_byte_information>")
    set_tests_properties(native_invalid_byte_character_information PROPERTIES TIMEOUT 60)
    add_test(NAME native_character_info_hang_monitor COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_windows_hang_monitor.py" -v)
    set_tests_properties(native_character_info_hang_monitor PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_HANG_MONITOR_EVIDENCE=${CMAKE_BINARY_DIR}/Testing/Temporary/character-info-hang-monitor;WXNOTEPAD_GUI_PROBE=$<TARGET_FILE:sdk_capabilities>")
else()
    add_editor_test(native_byte_information native_invalid_byte_character_information 60)
endif()
add_editor_test(search_continuation original_search_continuation 60)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.27")
    set_tests_properties(original_search_continuation PROPERTIES
        TIMEOUT_SIGNAL_NAME SIGQUIT TIMEOUT_SIGNAL_GRACE_PERIOD 5)
endif()
add_test(NAME original_rtf_clipboard COMMAND clipboard_smoke)
set_tests_properties(original_rtf_clipboard PROPERTIES TIMEOUT 60 ENVIRONMENT "WXNOTEPAD_CLIPBOARD_SHAPES=rtf")
if(UNIX AND NOT APPLE)
    # Retain existing registration order; cover native borders with small
    # rendered status text at GTK scale 2 using the same full-paint checks.
    add_test(NAME original_shell_appearance_scale2 COMMAND shell_appearance)
    set_tests_properties(original_shell_appearance_scale2 PROPERTIES TIMEOUT 60
        ENVIRONMENT "GDK_SCALE=2;GDK_DPI_SCALE=0.5")
    add_editor_test(focus_acknowledgement native_focus_acknowledgement 20)
    add_test(NAME native_file_drop_overlap COMMAND stream_drag --file-drop)
    set_tests_properties(native_file_drop_overlap PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_FILE_DROP_OVERLAP=1")
    add_test(NAME native_localization_chooser_readiness COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/localization_chooser_readiness.py")
    set_tests_properties(native_localization_chooser_readiness PROPERTIES TIMEOUT 30)
    add_test(NAME native_search_feedback_release COMMAND search_continuation)
    set_tests_properties(native_search_feedback_release PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_SEARCH_FEEDBACK_RELEASE=1;WXNOTEPAD_NATIVE_KEY_DELAY_MS=150")
    add_test(NAME native_localization_chooser_popup_readiness COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/localization_chooser_readiness.py" --popup-delay)
    set_tests_properties(native_localization_chooser_popup_readiness PROPERTIES TIMEOUT 30)
    add_test(NAME native_localization_chooser_role_readiness COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/localization_chooser_readiness.py" --role-delay)
    set_tests_properties(native_localization_chooser_role_readiness PROPERTIES TIMEOUT 30)
endif()

add_gui_program(native_ui_layout tests/native_ui_layout.cpp app_shell)
add_dependencies(native_ui_layout wxnotepad_catalogs)
add_gui_program(dialog_layout tests/dialog_layout.cpp app_shell)
add_dependencies(dialog_layout wxnotepad_catalogs)
foreach(language 1033 2052 1028)
    add_test(NAME native_dialog_layout_${language} COMMAND dialog_layout ${language})
    set_tests_properties(native_dialog_layout_${language} PROPERTIES TIMEOUT 60)
    add_test(NAME native_replace_layout_${language} COMMAND native_ui_layout replace ${language})
    set_tests_properties(native_replace_layout_${language} PROPERTIES TIMEOUT 30)
    if(UNIX AND NOT APPLE)
        add_test(NAME native_status_baseline_${language} COMMAND native_ui_layout status ${language})
        set_tests_properties(native_status_baseline_${language} PROPERTIES TIMEOUT 30)
        foreach(scale 150 200)
            if(scale EQUAL 150)
                set(font_scale 0.75)
            else()
                set(font_scale 1)
            endif()
            add_test(NAME native_status_baseline_${language}_scale${scale} COMMAND native_ui_layout status ${language})
            set_tests_properties(native_status_baseline_${language}_scale${scale} PROPERTIES TIMEOUT 30
                ENVIRONMENT "GDK_SCALE=2;GDK_DPI_SCALE=${font_scale}")
        endforeach()
    endif()
endforeach()

add_editor_test(settings_store settings_store_ini_semantics 30)
add_editor_test(toolbar_customization original_toolbar_customization 60)
add_dependencies(toolbar_customization wxnotepad_catalogs)
foreach(language 2052 1028)
    add_test(NAME original_toolbar_customization_${language} COMMAND toolbar_customization ${language})
    set_tests_properties(original_toolbar_customization_${language} PROPERTIES TIMEOUT 60)
endforeach()
foreach(configuration malformed clamped unsupported invalid duplicate bounded numeric negative oversized)
    add_test(NAME original_toolbar_${configuration} COMMAND toolbar_customization 1033 ${configuration})
    set_tests_properties(original_toolbar_${configuration} PROPERTIES TIMEOUT 60)
endforeach()

if(WIN32)
    add_executable(clipboard_read_error tests/clipboard_read_error.cpp)
    target_link_libraries(clipboard_read_error PRIVATE wx::base)
    add_test(NAME native_clipboard_read_error_identity COMMAND clipboard_read_error)
    set_tests_properties(native_clipboard_read_error_identity PROPERTIES TIMEOUT 20)
endif()

if(WIN32)
    add_test(NAME native_localization_button_readiness COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/localization_button_readiness.py")
    set_tests_properties(native_localization_button_readiness PROPERTIES TIMEOUT 30)
endif()

add_gui_program(extra_escape tests/extra_escape.cpp app_shell)
add_test(NAME original_extra_escape COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:extra_escape>")
set_tests_properties(original_extra_escape PROPERTIES TIMEOUT 60)
if(WIN32)
    add_gui_program(ime_escape tests/ime_escape.cpp app_shell)
    target_link_libraries(ime_escape PRIVATE imm32 comctl32)
    add_test(NAME windows_pinyin_escape_gdi COMMAND ime_escape 0)
    add_test(NAME windows_pinyin_escape_directwrite COMMAND ime_escape 1)
    set_tests_properties(windows_pinyin_escape_gdi windows_pinyin_escape_directwrite PROPERTIES
        TIMEOUT 45 SKIP_RETURN_CODE 77)
endif()
add_test(NAME original_extra_escape_lifecycle COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/extra_escape_process.py" "$<TARGET_FILE:extra_escape>")
set_tests_properties(original_extra_escape_lifecycle PROPERTIES TIMEOUT 120)
add_test(NAME packaged_extra_escape_localization COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/extra_escape_localization.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/extra-escape-localization")
set_tests_properties(packaged_extra_escape_localization PROPERTIES TIMEOUT 120)

add_editor_test(window_title original_window_title 60)
target_compile_definitions(window_title PRIVATE
    "WINDOW_TITLE_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/window_title_reference.tsv\"")
add_dependencies(window_title wxnotepad_catalogs)
if(WIN32)
    add_test(NAME original_window_title_native_ansi COMMAND window_title --native-ansi)
    set_tests_properties(original_window_title_native_ansi PROPERTIES TIMEOUT 60)
endif()
foreach(language zh_CN zh_TW)
    add_test(NAME original_window_title_${language} COMMAND window_title --localized ${language})
    set_tests_properties(original_window_title_${language} PROPERTIES TIMEOUT 60)
endforeach()
add_test(NAME original_window_title_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_title_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(original_window_title_process PROPERTIES TIMEOUT 180)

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
add_test(NAME original_java_csharp_kotlin_process COMMAND "${Python3_EXECUTABLE}"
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
    add_test(NAME original_css_sql_process_${language} COMMAND "${Python3_EXECUTABLE}"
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
add_test(NAME original_batch_powershell_autohotkey_process COMMAND "${Python3_EXECUTABLE}"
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

add_test(NAME packaged_current_file_window COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/current_file_window_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/current-file-window")
set_tests_properties(packaged_current_file_window PROPERTIES TIMEOUT 120)
foreach(scenario policy encodings failures history)
    add_test(NAME packaged_current_file_window_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/current_file_window_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/current-file-window-${scenario}")
    set_tests_properties(packaged_current_file_window_${scenario} PROPERTIES TIMEOUT 120)
endforeach()
if(WIN32)
    foreach(scenario basic history)
        add_test(NAME packaged_current_file_window_gdi_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/current_file_window_process.py" "$<TARGET_FILE:wxnotepad>"
            --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario} --rendering-technology 0
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/current-file-window-gdi-${scenario}")
        set_tests_properties(packaged_current_file_window_gdi_${scenario} PROPERTIES TIMEOUT 120)
    endforeach()
endif()
if(UNIX)
    add_test(NAME packaged_current_file_window_installed COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/current_file_window_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario installed
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/current-file-window-installed")
    set_tests_properties(packaged_current_file_window_installed PROPERTIES TIMEOUT 120)
endif()

add_gui_program(selection_actions tests/selection_actions.cpp app_shell)
add_dependencies(selection_actions run_command_child wxnotepad_catalogs)
add_test(NAME original_selection_actions COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/selection_actions_process.py" "$<TARGET_FILE:selection_actions>")
set_tests_properties(original_selection_actions PROPERTIES TIMEOUT 90)
if(WIN32)
    add_test(NAME original_selection_actions_gdi COMMAND selection_actions --gdi)
    set_tests_properties(original_selection_actions_gdi PROPERTIES TIMEOUT 90)
endif()

add_editor_test(syntax_build_patch original_ini_make_diff_schemes 90)
target_compile_definitions(syntax_build_patch PRIVATE
    "BUILD_PATCH_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/build_patch_reference.tsv\""
    "BUILD_PATCH_OPERATIONS_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/build_patch_operations_reference.tsv\""
    "BUILD_PATCH_POLICIES_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/build_patch_policies_reference.tsv\""
    "BUILD_PATCH_COMPLETIONS_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/build_patch_completions_reference.tsv\"")
if(WIN32)
    add_test(NAME original_ini_make_diff_schemes_gdi COMMAND syntax_build_patch)
    set_tests_properties(original_ini_make_diff_schemes_gdi PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_BUILD_PATCH_GDI=1")
endif()

add_test(NAME original_ini_content_detection COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/build_patch_detection_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(original_ini_content_detection PROPERTIES TIMEOUT 90)
foreach(language IN ITEMS en zh_CN zh_TW)
    add_test(NAME original_build_patch_process_${language} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/build_patch_process.py" "$<TARGET_FILE:wxnotepad>" --language "${language}")
    set_tests_properties(original_build_patch_process_${language} PROPERTIES TIMEOUT 120)
    if(WIN32)
        add_test(NAME original_build_patch_process_gdi_${language} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/build_patch_process.py" "$<TARGET_FILE:wxnotepad>"
            --language "${language}" --gdi)
        set_tests_properties(original_build_patch_process_gdi_${language} PROPERTIES TIMEOUT 120)
    endif()
endforeach()

add_test(NAME original_style_extension_precedence COMMAND style_themes associations)
set_tests_properties(original_style_extension_precedence PROPERTIES TIMEOUT 60)

add_test(NAME original_style_caret_contrast COMMAND style_themes caret)
set_tests_properties(original_style_caret_contrast PROPERTIES TIMEOUT 60)

add_test(NAME original_style_whitespace_alpha COMMAND style_themes whitespace)
set_tests_properties(original_style_whitespace_alpha PROPERTIES TIMEOUT 60)

if(WIN32 OR (UNIX AND NOT APPLE))
    add_gui_program(style_locale tests/style_locale.cpp app_shell)
    if(WIN32)
        target_sources(style_locale PRIVATE tests/style_locale_directwrite.cpp tests/style_locale_windows_defaults.cpp)
        target_include_directories(style_locale PRIVATE src/editor/platform
            "${NOTEPAD4_SOURCE}/scintilla/win32" "${NOTEPAD4_SOURCE}/scintilla/src"
            "${NOTEPAD4_SOURCE}/scintilla/lexlib" "${directwrite_generated}")
        target_compile_definitions(style_locale PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
    elseif(UNIX AND NOT APPLE)
        target_sources(style_locale PRIVATE tests/style_locale_gtk.cpp)
        target_include_directories(style_locale PRIVATE src/editor/platform
            "${NOTEPAD4_SOURCE}/scintilla/src" "${NOTEPAD4_SOURCE}/scintilla/lexlib")
    endif()
    add_test(NAME original_style_native_font_locale COMMAND style_locale)
    set_tests_properties(original_style_native_font_locale PROPERTIES TIMEOUT 60)
endif()

add_editor_test(japanese_korean_encoding original_japanese_korean_encoding 90 tests/cjk_codecs/japanese_korean_encoding.cpp)
target_include_directories(japanese_korean_encoding PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_compile_definitions(japanese_korean_encoding PRIVATE
    "JAPANESE_KOREAN_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/cjk_codecs/fixtures/cp932_cp949\"")
add_test(NAME original_japanese_korean_encoding_native_keys COMMAND japanese_korean_encoding)
set_tests_properties(original_japanese_korean_encoding_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_JAPANESE_KOREAN_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_japanese_korean_localized_${language} COMMAND japanese_korean_encoding)
    set_tests_properties(original_japanese_korean_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_JAPANESE_KOREAN_NATIVE_KEYS=1;WXNOTEPAD_JAPANESE_KOREAN_LANGUAGE=${language}")
endforeach()
add_dependencies(japanese_korean_encoding wxnotepad_catalogs)

add_test(NAME original_japanese_korean_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/japanese_korean_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/japanese-korean-process")
set_tests_properties(original_japanese_korean_process PROPERTIES TIMEOUT 90)

add_editor_test(syntax_dynamic_languages original_ruby_perl_tcl_schemes 90)
set(dynamic_language_references
    "DYNAMIC_LANGUAGES_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/dynamic_languages_reference.tsv\""
    "DYNAMIC_OPERATIONS_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/dynamic_operations_reference.tsv\"")
target_compile_definitions(syntax_dynamic_languages PRIVATE ${dynamic_language_references})
if(WIN32)
    add_test(NAME original_ruby_perl_tcl_dpi96 COMMAND syntax_dynamic_languages)
    set_tests_properties(original_ruby_perl_tcl_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_DYNAMIC_DPI96=1")
    add_gui_program(directwrite_dynamic_languages tests/syntax_dynamic_languages.cpp app_shell)
    target_compile_definitions(directwrite_dynamic_languages PRIVATE WXNOTEPAD_TEST_DIRECTWRITE ${dynamic_language_references})
    add_test(NAME original_ruby_perl_tcl_directwrite COMMAND directwrite_dynamic_languages)
    set_tests_properties(original_ruby_perl_tcl_directwrite PROPERTIES TIMEOUT 90)
    add_test(NAME original_ruby_perl_tcl_directwrite_dpi96 COMMAND directwrite_dynamic_languages)
    set_tests_properties(original_ruby_perl_tcl_directwrite_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_DYNAMIC_DPI96=1")
else()
    add_test(NAME original_ruby_perl_tcl_scale2 COMMAND syntax_dynamic_languages)
    set_tests_properties(original_ruby_perl_tcl_scale2 PROPERTIES TIMEOUT 90
        ENVIRONMENT "GDK_SCALE=2;GDK_DPI_SCALE=1")
endif()
add_test(NAME original_ruby_perl_tcl_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/dynamic_languages_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/dynamic-languages-process")
set_tests_properties(original_ruby_perl_tcl_process PROPERTIES TIMEOUT 180)
if(WIN32)
    add_test(NAME original_ruby_perl_tcl_process_gdi COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/dynamic_languages_process.py" "$<TARGET_FILE:wxnotepad>" --gdi
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/dynamic-languages-process-gdi")
    set_tests_properties(original_ruby_perl_tcl_process_gdi PROPERTIES TIMEOUT 180)
endif()

# Append to preserve existing test order and runner partitions.
add_editor_test(font_quality original_font_quality_menu 60)
target_include_directories(font_quality PRIVATE src/editor/platform
    "${NOTEPAD4_SOURCE}/scintilla/src" "${NOTEPAD4_SOURCE}/scintilla/lexlib")
if(WIN32)
    target_sources(font_quality PRIVATE tests/font_quality_measurement.cpp)
    target_compile_definitions(font_quality PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
    target_link_libraries(font_quality PRIVATE imm32)
endif()
add_test(NAME original_font_quality_lifecycle COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/font_quality_process.py" "$<TARGET_FILE:font_quality>")
set_tests_properties(original_font_quality_lifecycle PROPERTIES TIMEOUT 120)
if(WIN32)
    add_test(NAME original_font_quality_composition COMMAND font_quality --composition)
    set_tests_properties(original_font_quality_composition PROPERTIES TIMEOUT 60)
    add_test(NAME original_font_quality_menu_dpi96 COMMAND font_quality)
    add_test(NAME original_font_quality_composition_dpi96 COMMAND font_quality --composition)
    set_tests_properties(original_font_quality_menu_dpi96 original_font_quality_composition_dpi96 PROPERTIES
        TIMEOUT 60 ENVIRONMENT "WXNOTEPAD_FONT_QUALITY_DPI96=1")
    foreach(technology RANGE 0 1)
        foreach(quality RANGE 0 3)
            add_test(NAME windows_font_quality_pinyin_${technology}_${quality} COMMAND ime_input ${technology} ${quality})
            set_tests_properties(windows_font_quality_pinyin_${technology}_${quality} PROPERTIES
                TIMEOUT 45 SKIP_RETURN_CODE 77)
        endforeach()
    endforeach()
endif()

add_editor_test(syntax_csv original_csv_schemes 90)
target_compile_definitions(syntax_csv PRIVATE "CSV_OPTIONS_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/csv_options_reference.tsv\""
    "CSV_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/csv_reference.tsv\"")
if(WIN32)
    add_test(NAME original_csv_schemes_gdi COMMAND syntax_csv)
    set_tests_properties(original_csv_schemes_gdi PROPERTIES TIMEOUT 90 ENVIRONMENT "WXNOTEPAD_CSV_GDI=1")
endif()
add_dependencies(syntax_csv wxnotepad_catalogs)
foreach(language IN ITEMS 1033 2052 1028)
    add_test(NAME original_csv_layout_${language} COMMAND syntax_csv)
    set_tests_properties(original_csv_layout_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_CSV_LANGUAGE=${language}")
    if(WIN32)
        add_test(NAME original_csv_layout_dpi96_${language} COMMAND syntax_csv)
        set_tests_properties(original_csv_layout_dpi96_${language} PROPERTIES TIMEOUT 90
            ENVIRONMENT "WXNOTEPAD_CSV_LANGUAGE=${language};WXNOTEPAD_CSV_DPI96=1")
    endif()
endforeach()
add_test(NAME original_csv_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/csv_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_CURRENT_BINARY_DIR}")
set_tests_properties(original_csv_process PROPERTIES TIMEOUT 120)
if(WIN32)
    add_test(NAME original_csv_process_gdi COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/csv_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_CURRENT_BINARY_DIR}" --gdi)
    set_tests_properties(original_csv_process_gdi PROPERTIES TIMEOUT 120)
endif()

add_test(NAME packaged_startup_options COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_options PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_multifile COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_multifile_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_multifile PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_multifile_default COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_multifile_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario default)
set_tests_properties(packaged_startup_multifile_default PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_multifile_counts COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_multifile_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario counts)
set_tests_properties(packaged_startup_multifile_counts PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_multifile_single COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_multifile_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario single)
set_tests_properties(packaged_startup_multifile_single PROPERTIES TIMEOUT 120)
foreach(scenario IN ITEMS directory failures)
    add_test(NAME packaged_startup_multifile_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_multifile_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario})
    set_tests_properties(packaged_startup_multifile_${scenario} PROPERTIES TIMEOUT 120)
endforeach()
if(NOT WIN32)
    add_test(NAME packaged_startup_multifile_installed COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_multifile_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario installed)
    set_tests_properties(packaged_startup_multifile_installed PROPERTIES TIMEOUT 120)
endif()
foreach(language IN ITEMS en zh_CN zh_TW)
    add_test(NAME packaged_startup_multifile_matrix_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_multifile_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario matrix --language ${language})
    set_tests_properties(packaged_startup_multifile_matrix_${language} PROPERTIES TIMEOUT 120)
endforeach()
add_test(NAME packaged_startup_encodings COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario encodings)
set_tests_properties(packaged_startup_encodings PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_positions COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario positions)
set_tests_properties(packaged_startup_positions PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_display_columns COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario display)
set_tests_properties(packaged_startup_display_columns PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_readonly COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario readonly)
set_tests_properties(packaged_startup_readonly PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_help COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario help)
set_tests_properties(packaged_startup_help PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_missing_files COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario missing)
set_tests_properties(packaged_startup_missing_files PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_failures COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario failures)
set_tests_properties(packaged_startup_failures PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_encoding_identities COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario identities)
set_tests_properties(packaged_startup_encoding_identities PROPERTIES TIMEOUT 120)
if(UNIX)
    add_test(NAME packaged_startup_installed COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario installed)
    set_tests_properties(packaged_startup_installed PROPERTIES TIMEOUT 120)
endif()

add_test(NAME packaged_startup_missing_parameters COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_options_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario missing-parameters)
set_tests_properties(packaged_startup_missing_parameters PROPERTIES TIMEOUT 120)

add_test(NAME packaged_window_routing_settings COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-settings")
set_tests_properties(packaged_window_routing_settings PROPERTIES TIMEOUT 120)
add_test(NAME packaged_window_routing_same COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-same" --scenario same)
set_tests_properties(packaged_window_routing_same PROPERTIES TIMEOUT 120)
add_test(NAME packaged_window_routing_forward COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-forward" --scenario forward)
set_tests_properties(packaged_window_routing_forward PROPERTIES TIMEOUT 120)
foreach(language en zh_CN zh_TW)
    add_test(NAME packaged_window_routing_matrix_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-matrix-${language}"
        --scenario matrix --language ${language})
    set_tests_properties(packaged_window_routing_matrix_${language} PROPERTIES TIMEOUT 120)
    add_test(NAME packaged_window_routing_policy_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-policy-${language}"
        --scenario policy --language ${language})
    set_tests_properties(packaged_window_routing_policy_${language} PROPERTIES TIMEOUT 120)
    add_test(NAME packaged_window_routing_busy_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-busy-${language}"
        --scenario busy --language ${language})
    set_tests_properties(packaged_window_routing_busy_${language} PROPERTIES TIMEOUT 120)
    foreach(scenario closing sessions activation forward-current force-new)
        add_test(NAME packaged_window_routing_${scenario}_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
            --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-${scenario}-${language}"
            --scenario ${scenario} --language ${language})
        set_tests_properties(packaged_window_routing_${scenario}_${language} PROPERTIES TIMEOUT 120)
    endforeach()
    if(UNIX)
        add_test(NAME packaged_window_routing_startup-id_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
            --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-startup-id-${language}"
            --scenario startup-id --language ${language})
        set_tests_properties(packaged_window_routing_startup-id_${language} PROPERTIES TIMEOUT 120)
    endif()
endforeach()
add_test(NAME packaged_window_routing_aliases COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-aliases" --scenario aliases)
set_tests_properties(packaged_window_routing_aliases PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_csv COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_csv_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_csv PROPERTIES TIMEOUT 120)
add_test(NAME packaged_window_routing_csv COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_csv_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --forward)
set_tests_properties(packaged_window_routing_csv PROPERTIES TIMEOUT 120)

foreach(language en zh_CN zh_TW)
    add_test(NAME packaged_window_routing_policy_pending_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-policy-pending-${language}"
        --scenario policy-pending --language ${language})
    set_tests_properties(packaged_window_routing_policy_pending_${language} PROPERTIES TIMEOUT 120)
endforeach()
if(UNIX)
    add_test(NAME packaged_window_routing_policy_disconnect COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-policy-disconnect"
        --scenario policy-disconnect)
    set_tests_properties(packaged_window_routing_policy_disconnect PROPERTIES TIMEOUT 120)
    add_test(NAME native_x11_routing_map_readiness COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_routing_readiness.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/window-routing-map-readiness")
    set_tests_properties(native_x11_routing_map_readiness PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
endif()

add_gui_program(always_on_top tests/always_on_top.cpp app_shell)
add_gui_program(window_transparency tests/window_transparency.cpp app_shell)
add_dependencies(window_transparency wxnotepad_catalogs)
foreach(language 1033 2052 1028)
    add_test(NAME original_window_transparency_${language} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/composited_x11_session.py" "$<TARGET_FILE:window_transparency>" ${language} full)
    set_tests_properties(original_window_transparency_${language} PROPERTIES TIMEOUT 60)
endforeach()
add_dependencies(always_on_top wxnotepad_catalogs)
if(UNIX)
    add_test(NAME original_window_transparency_unavailable COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:window_transparency>" 1033 unavailable)
    set_tests_properties(original_window_transparency_unavailable PROPERTIES TIMEOUT 60)
endif()
foreach(language 1033 2052 1028)
    add_test(NAME original_always_on_top_${language} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:always_on_top>" ${language})
    set_tests_properties(original_always_on_top_${language} PROPERTIES TIMEOUT 60)
endforeach()
add_test(NAME packaged_always_on_top COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/always_on_top_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_always_on_top PROPERTIES TIMEOUT 120)
add_test(NAME packaged_always_on_top_lifecycle COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/always_on_top_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario lifecycle)
set_tests_properties(packaged_always_on_top_lifecycle PROPERTIES TIMEOUT 120)
if(UNIX)
    add_test(NAME packaged_always_on_top_installed COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/always_on_top_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --installed)
    set_tests_properties(packaged_always_on_top_installed PROPERTIES TIMEOUT 120)
    add_test(NAME native_managed_x11_readiness COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_readiness.py")
    set_tests_properties(native_managed_x11_readiness PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
endif()

add_gui_program(syntax_detection tests/syntax_detection.cpp editor_runtime)
add_test(NAME syntax_detection_contracts COMMAND syntax_detection)
set_tests_properties(syntax_detection_contracts PROPERTIES TIMEOUT 30)

if(WIN32)
    add_test(NAME native_base64_clipboard_error COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/base64_clipboard_error.py" "$<TARGET_FILE:base64_conversion>")
    set_tests_properties(native_base64_clipboard_error PROPERTIES TIMEOUT 20)
endif()

add_test(NAME packaged_file_favorites COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/file_favorites_packaged.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/file-favorites")
set_tests_properties(packaged_file_favorites PROPERTIES TIMEOUT 180)

add_editor_test(code_format original_code_format 120)
target_compile_definitions(code_format PRIVATE
    "CODE_FORMAT_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/code_format_reference.tsv\""
    "CODE_FORMAT_FILES_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/code_format_files_reference.tsv\"")
add_test(NAME packaged_code_format_localization COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/code_format_localization.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/code-format-localization")
set_tests_properties(packaged_code_format_localization PROPERTIES TIMEOUT 120)
add_editor_test(calculate_expression original_calculate_expression 60)
add_test(NAME packaged_calculate_expression COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/calculate_expression_packaged.py" "$<TARGET_FILE:wxnotepad>"
    --cmake "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/calculation-package")
set_tests_properties(packaged_calculate_expression PROPERTIES TIMEOUT 180)

add_gui_program(window_position tests/window_position.cpp app_shell)
add_test(NAME original_window_position COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:window_position>")
set_tests_properties(original_window_position PROPERTIES TIMEOUT 60)
add_test(NAME original_window_position_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_position_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(original_window_position_process PROPERTIES TIMEOUT 90)
add_test(NAME original_window_position_displays COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_position_displays.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(original_window_position_displays PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_gui_program(window_position_geometry tests/window_position_geometry.cpp app_shell)
    target_link_options(window_position_geometry PRIVATE -Wl,--wrap=gdk_window_get_frame_extents)
    add_test(NAME native_window_position_geometry COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:window_position_geometry>")
    set_tests_properties(native_window_position_geometry PROPERTIES TIMEOUT 15 SKIP_RETURN_CODE 77)
endif()

add_editor_test(modify_number original_modify_number 90)
add_test(NAME original_modify_number_zh_cn COMMAND modify_number 2052)
add_test(NAME original_modify_number_zh_tw COMMAND modify_number 1028)
set_tests_properties(original_modify_number_zh_cn original_modify_number_zh_tw PROPERTIES TIMEOUT 90)
add_test(NAME packaged_modify_number COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/modify_number_packaged.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/modify-number-package")
set_tests_properties(packaged_modify_number PROPERTIES TIMEOUT 120)

add_editor_test(width_kana original_width_kana 90)
target_compile_definitions(width_kana PRIVATE
    "WIDTH_KANA_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/width_kana_reference.tsv\""
    "WIDTH_KANA_STATES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/width_kana_states.tsv\"")
add_test(NAME packaged_width_kana COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/width_kana_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/width-kana-package")
set_tests_properties(packaged_width_kana PROPERTIES TIMEOUT 120)

add_test(NAME packaged_color_modes COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/color_mode_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/color-modes")
set_tests_properties(packaged_color_modes PROPERTIES TIMEOUT 180)
if(UNIX AND NOT APPLE)
    add_test(NAME packaged_color_mode_external_theme COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/color_mode_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/color-mode-external-theme"
        --scenario external-theme)
    set_tests_properties(packaged_color_mode_external_theme PROPERTIES TIMEOUT 180)
    add_test(NAME packaged_color_mode_startup_refusal COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/color_mode_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/color-mode-startup-refusal"
        --scenario startup-refusal)
    set_tests_properties(packaged_color_mode_startup_refusal PROPERTIES TIMEOUT 180)
    add_test(NAME packaged_color_mode_gtk_high_contrast COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/color_mode_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/color-mode-gtk-high-contrast"
        --scenario gtk-high-contrast)
    set_tests_properties(packaged_color_mode_gtk_high_contrast PROPERTIES TIMEOUT 180)
    add_test(NAME packaged_color_mode_portal COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/color_mode_portal.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/color-mode-portal")
    set_tests_properties(packaged_color_mode_portal PROPERTIES TIMEOUT 180)
endif()

# Original Swift and Zig complete scheme/operation parity.
add_editor_test(syntax_swift_zig original_swift_zig_schemes 90)
set(swift_zig_references
    "SWIFT_ZIG_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/swift_zig_reference.tsv\""
    "SWIFT_ZIG_OPERATIONS_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/swift_zig_operations_reference.tsv\"")
target_compile_definitions(syntax_swift_zig PRIVATE ${swift_zig_references})
if(WIN32)
    add_test(NAME original_swift_zig_dpi96 COMMAND syntax_swift_zig)
    set_tests_properties(original_swift_zig_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SWIFT_ZIG_DPI96=1")
    add_gui_program(directwrite_swift_zig tests/syntax_swift_zig.cpp app_shell)
    target_compile_definitions(directwrite_swift_zig PRIVATE WXNOTEPAD_TEST_DIRECTWRITE ${swift_zig_references})
    add_test(NAME original_swift_zig_directwrite COMMAND directwrite_swift_zig)
    set_tests_properties(original_swift_zig_directwrite PROPERTIES TIMEOUT 90)
    add_test(NAME original_swift_zig_directwrite_dpi96 COMMAND directwrite_swift_zig)
    set_tests_properties(original_swift_zig_directwrite_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SWIFT_ZIG_DPI96=1")
else()
    add_test(NAME original_swift_zig_scale2 COMMAND syntax_swift_zig)
    set_tests_properties(original_swift_zig_scale2 PROPERTIES TIMEOUT 90
        ENVIRONMENT "GDK_SCALE=2;GDK_DPI_SCALE=1")
endif()
add_test(NAME original_swift_zig_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/swift_zig_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/swift-zig-process")
set_tests_properties(original_swift_zig_process PROPERTIES TIMEOUT 180)
if(WIN32)
    add_test(NAME original_swift_zig_process_gdi COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/swift_zig_process.py" "$<TARGET_FILE:wxnotepad>" --gdi
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/swift-zig-process-gdi")
    set_tests_properties(original_swift_zig_process_gdi PROPERTIES TIMEOUT 180)
endif()

add_editor_test(single_byte_encoding original_single_byte_encoding 90)
target_compile_definitions(single_byte_encoding PRIVATE
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_303\"")
add_test(NAME original_single_byte_native_keys COMMAND single_byte_encoding)
set_tests_properties(original_single_byte_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_single_byte_localized_${language} COMMAND single_byte_encoding)
    set_tests_properties(original_single_byte_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()
add_dependencies(single_byte_encoding wxnotepad_catalogs)
add_test(NAME original_single_byte_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/single_byte_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/single-byte-process")
set_tests_properties(original_single_byte_process PROPERTIES TIMEOUT 90)

add_test(NAME packaged_evaluate_expression COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/calculate_expression_packaged.py" "$<TARGET_FILE:wxnotepad>"
    --cmake "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/evaluation-package" --evaluate)
set_tests_properties(packaged_evaluate_expression PROPERTIES TIMEOUT 180)

add_editor_test(chinese_conversion original_chinese_conversion 60)
target_compile_definitions(chinese_conversion PRIVATE
    "CHINESE_STATE_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/chinese_reference.tsv\""
    "CHINESE_FILE_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/chinese_files_reference.tsv\"")
add_test(NAME packaged_chinese_conversion COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/chinese_conversion_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/chinese-conversion-package")
set_tests_properties(packaged_chinese_conversion PROPERTIES TIMEOUT 180)

add_editor_test(full_catalog_detection original_full_catalog_detection 30)

add_gui_program(syntax_all_schemes tests/syntax_all_schemes.cpp app_shell)
target_compile_definitions(syntax_all_schemes PRIVATE
    "ALL_SCHEMES_REFERENCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data\"")
foreach(group RANGE 0 5)
    add_test(NAME original_all_schemes_${group} COMMAND syntax_all_schemes ${group})
    set_tests_properties(original_all_schemes_${group} PROPERTIES TIMEOUT 60)
endforeach()

add_editor_test(all_scheme_comments original_all_scheme_comments 60)

add_editor_test(assembly_comment_preferences original_assembly_comment_preferences 60)

add_test(NAME original_scheme_added_base_filter_reachability_1 COMMAND syntax_save)
set_tests_properties(original_scheme_added_base_filter_reachability_1 PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_BASE_FILTER_REACHABILITY=1;WXNOTEPAD_BASE_FILTER_GROUP=added-first")
add_test(NAME original_scheme_added_base_filter_reachability_2 COMMAND syntax_save)
set_tests_properties(original_scheme_added_base_filter_reachability_2 PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_BASE_FILTER_REACHABILITY=1;WXNOTEPAD_BASE_FILTER_GROUP=added-second")

add_editor_test(latex_input_method original_latex_input_method 60)
add_test(NAME original_latex_input_settings_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/latex_input_settings_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(original_latex_input_settings_process PROPERTIES TIMEOUT 90)
foreach(language zh_CN zh_TW)
    add_test(NAME original_latex_input_settings_process_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/latex_input_settings_process.py" "$<TARGET_FILE:wxnotepad>"
        --language "${language}")
    set_tests_properties(original_latex_input_settings_process_${language} PROPERTIES TIMEOUT 90)
endforeach()

# Remaining Windows pages reuse the established public file/encoding seams in
# their own registered cases, retaining the existing cases and their deadlines.
add_gui_program(remaining_windows_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(remaining_windows_encoding PRIVATE REMAINING_WINDOWS_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_314\"")
add_dependencies(remaining_windows_encoding wxnotepad_catalogs)
add_test(NAME original_remaining_windows_encoding COMMAND remaining_windows_encoding)
set_tests_properties(original_remaining_windows_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_remaining_windows_native_keys COMMAND remaining_windows_encoding)
set_tests_properties(original_remaining_windows_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_remaining_windows_localized_${language} COMMAND remaining_windows_encoding)
    set_tests_properties(original_remaining_windows_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()
add_test(NAME original_remaining_windows_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/remaining_windows_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/remaining-windows-process")
set_tests_properties(original_remaining_windows_process PROPERTIES TIMEOUT 90)
add_test(NAME original_remaining_windows_current_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/remaining_windows_current_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/remaining-windows-current-process")
set_tests_properties(original_remaining_windows_current_process PROPERTIES TIMEOUT 90)

# ISO/KOI8 reuse the approved original file-flow seams.
add_gui_program(iso_koi8_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(iso_koi8_encoding PRIVATE ISO_KOI8_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_315\"")
add_dependencies(iso_koi8_encoding wxnotepad_catalogs)
add_test(NAME original_iso_koi8_encoding COMMAND iso_koi8_encoding)
set_tests_properties(original_iso_koi8_encoding PROPERTIES TIMEOUT 90)

add_test(NAME original_iso_koi8_native_keys COMMAND iso_koi8_encoding)
set_tests_properties(original_iso_koi8_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_iso_koi8_localized_${language} COMMAND iso_koi8_encoding)
    set_tests_properties(original_iso_koi8_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()
# Four pages per packaged scene retain the existing 90-second process budget.
foreach(group RANGE 0 3)
    add_test(NAME original_iso_koi8_process_${group} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso_koi8_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group ${group}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso-koi8-process-${group}")
    set_tests_properties(original_iso_koi8_process_${group} PROPERTIES TIMEOUT 90)
    add_test(NAME original_iso_koi8_current_process_${group} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso_koi8_current_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group ${group}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso-koi8-current-process-${group}")
    set_tests_properties(original_iso_koi8_current_process_${group} PROPERTIES TIMEOUT 90)
endforeach()
add_executable(iso_koi8_codec tests/iso_koi8_codec.cpp)
target_link_libraries(iso_koi8_codec PRIVATE editor_features)
target_compile_definitions(iso_koi8_codec PRIVATE
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_315\"")
if(MSVC)
    target_compile_options(iso_koi8_codec PRIVATE /utf-8)
endif()
add_test(NAME original_iso_koi8_codec COMMAND iso_koi8_codec)
set_tests_properties(original_iso_koi8_codec PROPERTIES TIMEOUT 30)

add_executable(oem_dos_codec tests/oem_dos_codec.cpp)
target_link_libraries(oem_dos_codec PRIVATE editor_features)
target_compile_definitions(oem_dos_codec PRIVATE
    "OEM_DOS_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_316\"")
if(MSVC)
    target_compile_options(oem_dos_codec PRIVATE /utf-8)
endif()
add_test(NAME original_oem_dos_codecs COMMAND oem_dos_codec)
set_tests_properties(original_oem_dos_codecs PROPERTIES TIMEOUT 30)

add_gui_program(oem_dos_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(oem_dos_encoding PRIVATE OEM_DOS_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_316\"")
add_dependencies(oem_dos_encoding wxnotepad_catalogs)
add_test(NAME original_oem_dos_encoding COMMAND oem_dos_encoding)
set_tests_properties(original_oem_dos_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_oem_dos_native_keys COMMAND oem_dos_encoding)
set_tests_properties(original_oem_dos_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_oem_dos_localized_${language} COMMAND oem_dos_encoding)
    set_tests_properties(original_oem_dos_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()

# Four pages per process case retain the original 90-second lifecycle guard.
foreach(group RANGE 0 3)
    add_test(NAME original_oem_dos_process_${group} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/oem_dos_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/oem-dos-process-${group}")
    set_tests_properties(original_oem_dos_process_${group} PROPERTIES TIMEOUT 90)
    add_test(NAME original_oem_dos_current_process_${group} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/oem_dos_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}" --current
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/oem-dos-current-process-${group}")
    set_tests_properties(original_oem_dos_current_process_${group} PROPERTIES TIMEOUT 90)
endforeach()

add_executable(mac_single_byte_codec tests/mac_single_byte_codec.cpp)
target_link_libraries(mac_single_byte_codec PRIVATE editor_features)
target_compile_definitions(mac_single_byte_codec PRIVATE
    "MAC_SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_317\"")
if(MSVC)
    target_compile_options(mac_single_byte_codec PRIVATE /utf-8)
endif()
add_test(NAME original_mac_single_byte_codecs COMMAND mac_single_byte_codec)
set_tests_properties(original_mac_single_byte_codecs PROPERTIES TIMEOUT 30)

# Macintosh single-byte pages retain the existing public file/menu seams.
add_gui_program(mac_single_byte_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(mac_single_byte_encoding PRIVATE MAC_SINGLE_BYTE_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_317\"")
add_dependencies(mac_single_byte_encoding wxnotepad_catalogs)
add_test(NAME original_mac_single_byte_encoding COMMAND mac_single_byte_encoding)
set_tests_properties(original_mac_single_byte_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_mac_single_byte_native_keys COMMAND mac_single_byte_encoding)
set_tests_properties(original_mac_single_byte_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_mac_single_byte_localized_${language} COMMAND mac_single_byte_encoding)
    set_tests_properties(original_mac_single_byte_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()

# Four pages per process case retain the existing 90-second lifecycle guard.
foreach(group RANGE 0 2)
    add_test(NAME original_mac_single_byte_process_${group} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/mac_single_byte_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-single-byte-process-${group}")
    set_tests_properties(original_mac_single_byte_process_${group} PROPERTIES TIMEOUT 90)
    add_test(NAME original_mac_single_byte_current_process_${group} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/mac_single_byte_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}" --current
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-single-byte-current-process-${group}")
    set_tests_properties(original_mac_single_byte_current_process_${group} PROPERTIES TIMEOUT 90)
endforeach()

add_executable(ebcdic_codec tests/ebcdic_codec.cpp)
target_link_libraries(ebcdic_codec PRIVATE editor_features)
target_compile_definitions(ebcdic_codec PRIVATE
    "EBCDIC_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_322\"")
if(MSVC)
    target_compile_options(ebcdic_codec PRIVATE /utf-8)
endif()
add_test(NAME original_ebcdic_codecs COMMAND ebcdic_codec)
set_tests_properties(original_ebcdic_codecs PROPERTIES TIMEOUT 30)

add_gui_program(ebcdic_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(ebcdic_encoding PRIVATE EBCDIC_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_322\"")
add_dependencies(ebcdic_encoding wxnotepad_catalogs)
add_test(NAME original_ebcdic_encoding COMMAND ebcdic_encoding)
set_tests_properties(original_ebcdic_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_ebcdic_native_keys COMMAND ebcdic_encoding)
set_tests_properties(original_ebcdic_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_ebcdic_localized_${language} COMMAND ebcdic_encoding)
    set_tests_properties(original_ebcdic_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()

# Three EBCDIC pages per process case retain the original 90-second lifecycle guard.
foreach(group RANGE 0 1)
    add_test(NAME original_ebcdic_process_${group} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ebcdic_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/ebcdic-process-${group}")
    set_tests_properties(original_ebcdic_process_${group} PROPERTIES TIMEOUT 90)
    add_test(NAME original_ebcdic_current_process_${group} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ebcdic_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}" --current
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/ebcdic-current-process-${group}")
    set_tests_properties(original_ebcdic_current_process_${group} PROPERTIES TIMEOUT 90)
endforeach()

# Append to preserve every existing test's registration order and runner partition.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(core_port_adapters tests/core_port_adapters.cpp)
    target_include_directories(core_port_adapters PRIVATE src)
    target_link_libraries(core_port_adapters PRIVATE wx::base Threads::Threads)
    target_link_options(core_port_adapters PRIVATE -Wl,--wrap=_ZNSt6chrono3_V212steady_clock3nowEv)
    add_subdirectory(tests/core_adapters)
endif()

add_executable(mac_cjk_codec tests/mac_cjk_codec.cpp)
target_link_libraries(mac_cjk_codec PRIVATE editor_features)
target_compile_definitions(mac_cjk_codec PRIVATE
    "MAC_CJK_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_320\"")
if(MSVC)
    target_compile_options(mac_cjk_codec PRIVATE /utf-8)
endif()
add_gui_program(mac_cjk_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(mac_cjk_encoding PRIVATE MAC_CJK_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_320\"")
add_dependencies(mac_cjk_encoding wxnotepad_catalogs)

add_executable(korean_multibyte_codec tests/korean_multibyte_codec.cpp)
target_link_libraries(korean_multibyte_codec PRIVATE editor_features)
target_compile_definitions(korean_multibyte_codec PRIVATE
    "KOREAN_MULTIBYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_319\"")
if(MSVC)
    target_compile_options(korean_multibyte_codec PRIVATE /utf-8)
endif()
add_gui_program(korean_multibyte_encoding tests/korean_multibyte_encoding.cpp app_shell)
target_compile_definitions(korean_multibyte_encoding PRIVATE
    "KOREAN_MULTIBYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_319\"")
add_dependencies(korean_multibyte_encoding wxnotepad_catalogs)

add_executable(euc_jp_codec tests/euc_jp_codec.cpp)
target_link_libraries(euc_jp_codec PRIVATE editor_features)
target_compile_definitions(euc_jp_codec PRIVATE
    "EUC_JP_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_318\"")
if(MSVC)
    target_compile_options(euc_jp_codec PRIVATE /utf-8)
endif()
add_gui_program(euc_jp_encoding tests/euc_jp_encoding.cpp app_shell)
target_compile_definitions(euc_jp_encoding PRIVATE
    "EUC_JP_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_318\"")
add_dependencies(euc_jp_encoding wxnotepad_catalogs)

add_executable(iso2022_jp_codec tests/iso2022_jp_codec.cpp)
target_link_libraries(iso2022_jp_codec PRIVATE editor_features)
target_compile_definitions(iso2022_jp_codec PRIVATE
    ISO2022_JP_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/encoding_324")
if(MSVC)
    target_compile_options(iso2022_jp_codec PRIVATE /utf-8)
endif()
add_gui_program(iso2022_jp_encoding tests/iso2022_jp_encoding.cpp app_shell)
target_compile_definitions(iso2022_jp_encoding PRIVATE
    ISO2022_JP_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/encoding_324")
add_dependencies(iso2022_jp_encoding wxnotepad_catalogs)

# Register new CJK cases after the existing fuzz and core-adapter child directories.
add_subdirectory(tests/cjk_codecs)

if(WIN32)
    add_gui_program(hangul_transliteration tests/hangul_transliteration.cpp app_shell)
    target_compile_definitions(hangul_transliteration PRIVATE
        "HANGUL_STATE_REFERENCE=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/hangul_reference.tsv\"")
    add_subdirectory(tests/hangul_transliteration)
    add_gui_program(latin_transliteration tests/latin_transliteration.cpp app_shell)
    target_compile_definitions(latin_transliteration PRIVATE
        "LATIN_REFERENCE=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/latin_reference.tsv\""
        "LATIN_FILES=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/latin_files_reference.tsv\"")
    add_dependencies(latin_transliteration wxnotepad_catalogs)
    add_subdirectory(tests/latin_transliteration)
endif()

add_gui_program(file_properties_links tests/file_properties_links.cpp app_shell)
add_dependencies(file_properties_links wxnotepad_catalogs)
add_subdirectory(tests/file_properties_links)

add_executable(iso2022_kr_cn_codec tests/iso2022_kr_cn_codec.cpp)
target_link_libraries(iso2022_kr_cn_codec PRIVATE editor_features)
target_compile_definitions(iso2022_kr_cn_codec PRIVATE
    "ISO2022_KR_CN_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_325\"")
if(MSVC)
    target_compile_options(iso2022_kr_cn_codec PRIVATE /utf-8)
endif()
add_gui_program(iso2022_kr_cn_encoding tests/iso2022_kr_cn_encoding.cpp app_shell)
target_compile_definitions(iso2022_kr_cn_encoding PRIVATE
    "ISO2022_KR_CN_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_325\"")
add_dependencies(iso2022_kr_cn_encoding wxnotepad_catalogs)

add_executable(chinese_cns_codec tests/chinese_cns_codec.cpp)
target_link_libraries(chinese_cns_codec PRIVATE editor_features)
target_compile_definitions(chinese_cns_codec PRIVATE
    "CHINESE_CNS_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_321\"")
if(MSVC)
    target_compile_options(chinese_cns_codec PRIVATE /utf-8)
endif()
add_test(NAME original_chinese_cns_codec COMMAND chinese_cns_codec)
set_tests_properties(original_chinese_cns_codec PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")

add_gui_program(chinese_cns_encoding tests/chinese_cns_encoding.cpp app_shell)
target_compile_definitions(chinese_cns_encoding PRIVATE
    "CHINESE_CNS_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_321\"")
add_dependencies(chinese_cns_encoding wxnotepad_catalogs)
add_test(NAME original_chinese_cns_encoding COMMAND chinese_cns_encoding)
set_tests_properties(original_chinese_cns_encoding PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_chinese_cns_native_keys COMMAND chinese_cns_encoding)
set_tests_properties(original_chinese_cns_native_keys PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    ENVIRONMENT "WXNOTEPAD_CHINESE_CNS_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_chinese_cns_localized_${language} COMMAND chinese_cns_encoding)
    set_tests_properties(original_chinese_cns_localized_${language} PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
        ENVIRONMENT "WXNOTEPAD_CHINESE_CNS_NATIVE_KEYS=1;WXNOTEPAD_CHINESE_CNS_LANGUAGE=${language}")
endforeach()
foreach(direction source current)
    set(chinese_cns_direction)
    if(direction STREQUAL "current")
        set(chinese_cns_direction --current)
    endif()
    add_test(NAME original_chinese_cns_${direction}_process COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/chinese_cns_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${chinese_cns_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/chinese-cns-${direction}-process")
    set_tests_properties(original_chinese_cns_${direction}_process PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()
add_executable(utf7_hz_codec tests/utf7_hz_codec.cpp)
target_link_libraries(utf7_hz_codec PRIVATE editor_features)
target_compile_definitions(utf7_hz_codec PRIVATE
    "UTF7_HZ_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_323\"")
if(MSVC)
    target_compile_options(utf7_hz_codec PRIVATE /utf-8)
endif()
add_gui_program(utf7_hz_encoding tests/utf7_hz_encoding.cpp app_shell)
target_compile_definitions(utf7_hz_encoding PRIVATE
    "UTF7_HZ_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_323\"")
add_dependencies(utf7_hz_encoding wxnotepad_catalogs)
add_subdirectory(tests/utf7_hz)

add_editor_test(minimize_to_tray original_minimize_to_tray_preference 60)
add_dependencies(minimize_to_tray wxnotepad_catalogs)
foreach(language 2052 1028)
    add_test(NAME original_minimize_to_tray_preference_${language} COMMAND minimize_to_tray preference ${language})
    set_tests_properties(original_minimize_to_tray_preference_${language} PROPERTIES TIMEOUT 60)
endforeach()
if(UNIX AND NOT APPLE)
    target_compile_definitions(minimize_to_tray PRIVATE
        TRAY_NATIVE_DRIVER="${CMAKE_CURRENT_SOURCE_DIR}/tests/tray_native_host.py"
        TRAY_PYTHON="${Python3_EXECUTABLE}")
    add_test(NAME native_minimize_to_tray_kde COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" host)
    set_tests_properties(native_minimize_to_tray_kde PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_menu COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" menu)
    set_tests_properties(native_minimize_to_tray_kde_menu PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_lifecycle COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" lifecycle)
    set_tests_properties(native_minimize_to_tray_kde_lifecycle PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_host_loss COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" hostloss)
    set_tests_properties(native_minimize_to_tray_kde_host_loss PROPERTIES TIMEOUT 60)
    add_test(NAME packaged_minimize_to_tray_process COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/minimize_to_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/tray-process")
    set_tests_properties(packaged_minimize_to_tray_process PROPERTIES TIMEOUT 120)
    add_test(NAME native_minimize_to_tray_no_host COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:minimize_to_tray>" nohost)
    set_tests_properties(native_minimize_to_tray_no_host PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_publication_rejected COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/tray_publication_failure.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" rejected)
    set_tests_properties(native_minimize_to_tray_publication_rejected PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_rendered_icon COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" native)
    set_tests_properties(native_minimize_to_tray_kde_rendered_icon PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_rendered_menu COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" nativemenu)
    set_tests_properties(native_minimize_to_tray_kde_rendered_menu PROPERTIES TIMEOUT 60)
    foreach(language 2052 1028)
        add_test(NAME native_minimize_to_tray_kde_menu_${language} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" menu ${language})
        set_tests_properties(native_minimize_to_tray_kde_menu_${language} PROPERTIES TIMEOUT 60)
    endforeach()
elseif(WIN32)
    add_test(NAME native_minimize_to_tray_windows COMMAND minimize_to_tray native)
    set_tests_properties(native_minimize_to_tray_windows PROPERTIES TIMEOUT 60)
    add_test(NAME packaged_minimize_to_tray_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_SOURCE_DIR}/tests/minimize_to_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/tray-process")
    set_tests_properties(packaged_minimize_to_tray_process PROPERTIES TIMEOUT 120)
endif()

add_test(NAME packaged_startup_search COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_search PROPERTIES TIMEOUT 120)

foreach(scenario forms forward session)
    add_test(NAME packaged_startup_search_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario})
    set_tests_properties(packaged_startup_search_${scenario} PROPERTIES TIMEOUT 120)
endforeach()

foreach(language en zh_CN zh_TW)
    add_test(NAME packaged_startup_search_lifecycle_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario lifecycle --language ${language})
    set_tests_properties(packaged_startup_search_lifecycle_${language} PROPERTIES TIMEOUT 120)
endforeach()
add_test(NAME packaged_startup_search_multifile COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario multifile)
set_tests_properties(packaged_startup_search_multifile PROPERTIES TIMEOUT 120)

foreach(language en zh_CN zh_TW)
    add_test(NAME packaged_startup_search_feedback_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario feedback --language ${language})
    set_tests_properties(packaged_startup_search_feedback_${language} PROPERTIES TIMEOUT 120)
endforeach()

add_test(NAME packaged_startup_search_preferences COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario preferences)
set_tests_properties(packaged_startup_search_preferences PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_title_scheme COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_title_scheme_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_title_scheme PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_title_scheme_routing COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_title_scheme_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario routing)
set_tests_properties(packaged_startup_title_scheme_routing PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_title_scheme_parsing COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_title_scheme_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario parsing)
set_tests_properties(packaged_startup_title_scheme_parsing PROPERTIES TIMEOUT 120)

foreach(scenario lifecycle dispatch)
    add_test(NAME packaged_startup_title_scheme_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_title_scheme_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario})
    set_tests_properties(packaged_startup_title_scheme_${scenario} PROPERTIES TIMEOUT 120)
endforeach()

add_test(NAME packaged_startup_current_format COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_current_format PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_format_aliases COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario aliases)
set_tests_properties(packaged_startup_format_aliases PROPERTIES TIMEOUT 120)
foreach(language IN ITEMS en zh_CN zh_TW)
    add_test(NAME packaged_startup_format_routing_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_routes.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --language ${language})
    set_tests_properties(packaged_startup_format_routing_${language} PROPERTIES TIMEOUT 120)
endforeach()
add_test(NAME packaged_startup_format_multifile COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_routes.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario multifile)
set_tests_properties(packaged_startup_format_multifile PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_format_saves COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_routes.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario saves)
set_tests_properties(packaged_startup_format_saves PROPERTIES TIMEOUT 120)
foreach(scenario IN ITEMS ansi empty eol help)
    add_test(NAME packaged_startup_format_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario})
    set_tests_properties(packaged_startup_format_${scenario} PROPERTIES TIMEOUT 120)
endforeach()

add_test(NAME packaged_startup_search_combined COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario combined)
set_tests_properties(packaged_startup_search_combined PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_file_policy COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_file_policy_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_file_policy PROPERTIES TIMEOUT 120)
add_test(NAME packaged_empty_file_ansi_source COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_file_policy_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ansi-empty)
set_tests_properties(packaged_empty_file_ansi_source PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_file_monitor COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_file_policy_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario watch)
set_tests_properties(packaged_startup_file_monitor PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_file_policy_routed_failure COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_file_policy_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario route-error)
set_tests_properties(packaged_startup_file_policy_routed_failure PROPERTIES TIMEOUT 120)

foreach(language IN ITEMS en zh_CN zh_TW)
    foreach(scenario IN ITEMS quiet-matrix quiet-errors watch-matrix routing multifile)
        add_test(NAME packaged_startup_file_policy_${scenario}_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_file_policy_process.py" "$<TARGET_FILE:wxnotepad>"
            --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario} --language ${language})
        set_tests_properties(packaged_startup_file_policy_${scenario}_${language} PROPERTIES TIMEOUT 120)
    endforeach()
endforeach()

add_test(NAME packaged_startup_file_policy_persistence COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_file_policy_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario watch-persistence)
set_tests_properties(packaged_startup_file_policy_persistence PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_file_policy_decisions COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_file_policy_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario decisions)
set_tests_properties(packaged_startup_file_policy_decisions PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_routed_directory COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_directory_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_routed_directory PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_clipboard COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_clipboard_process.py" "$<TARGET_FILE:wxnotepad>"
    "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_clipboard PROPERTIES TIMEOUT 120)

foreach(scenario files ordering routing dispatch loads)
    add_test(NAME packaged_startup_clipboard_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_clipboard_process.py" "$<TARGET_FILE:wxnotepad>"
        "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario})
    set_tests_properties(packaged_startup_clipboard_${scenario} PROPERTIES TIMEOUT 120)
endforeach()

if(WIN32)
    add_test(NAME packaged_startup_clipboard_busy COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_clipboard_process.py" "$<TARGET_FILE:wxnotepad>"
        "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario busy)
    set_tests_properties(packaged_startup_clipboard_busy PROPERTIES TIMEOUT 120)
endif()

if(UNIX AND NOT APPLE)
    add_test(NAME packaged_start_in_tray COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/start_in_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/start-in-tray")
elseif(WIN32)
    add_test(NAME packaged_start_in_tray COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_SOURCE_DIR}/tests/start_in_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/start-in-tray")
endif()
set_tests_properties(packaged_start_in_tray PROPERTIES TIMEOUT 120)
if(UNIX AND NOT APPLE)
    add_test(NAME packaged_start_in_tray_no_host COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/start_in_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/start-in-tray-no-host"
        --fallback)
    add_test(NAME packaged_start_in_tray_publication_rejected COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/tray_publication_failure.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/start_in_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/start-in-tray-rejected"
        --fallback)
    set_tests_properties(packaged_start_in_tray_no_host packaged_start_in_tray_publication_rejected PROPERTIES TIMEOUT 120)
endif()

if(UNIX AND NOT APPLE)
    add_test(NAME packaged_startup_clipboard_tray COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/kde_tray_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/startup_clipboard_process.py" "$<TARGET_FILE:wxnotepad>"
        "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario tray)
elseif(WIN32)
    add_test(NAME packaged_startup_clipboard_tray COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_SOURCE_DIR}/tests/startup_clipboard_process.py" "$<TARGET_FILE:wxnotepad>"
        "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario tray)
endif()
set_tests_properties(packaged_startup_clipboard_tray PROPERTIES TIMEOUT 120)
