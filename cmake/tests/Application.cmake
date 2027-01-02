add_gui_program(document_tools tests/document_tools.cpp app_shell)
add_test(NAME original_document_tools COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/document_tools_process.py" "$<TARGET_FILE:document_tools>")
set_tests_properties(original_document_tools PROPERTIES TIMEOUT 60)
add_test(NAME packaged_document_tools_localization COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/document_tools_localization.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/document-tools-localization")
set_tests_properties(packaged_document_tools_localization PROPERTIES TIMEOUT 120)
if(UNIX)
    target_link_libraries(document_tools PRIVATE PkgConfig::GIO_UNIX)
    add_test(NAME packaged_document_tools_runtime COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/document_tools_process.py" "$<TARGET_FILE:document_tools>"
        --cmake-dir "${CMAKE_BINARY_DIR}")
    set_tests_properties(packaged_document_tools_runtime PROPERTIES TIMEOUT 60)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_gui_program(document_tools_directory_readiness tests/document_tools.cpp app_shell)
        target_sources(document_tools_directory_readiness PRIVATE tests/gtk_directory_load_order.cpp)
        target_compile_definitions(document_tools_directory_readiness PRIVATE WXNOTEPAD_TEST_DIRECTORY_LOAD_ORDER)
        target_link_libraries(document_tools_directory_readiness PRIVATE PkgConfig::GIO_UNIX)
        target_link_options(document_tools_directory_readiness PRIVATE
            -Wl,--wrap=g_file_enumerator_next_files_async -Wl,--wrap=g_file_enumerator_next_files_finish
            -Wl,--wrap=g_file_query_info_async)
        add_test(NAME native_document_tools_directory_readiness COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/document_tools_process.py" "$<TARGET_FILE:document_tools_directory_readiness>")
        set_tests_properties(native_document_tools_directory_readiness PROPERTIES TIMEOUT 60)
    endif()
endif()
add_gui_program(new_window tests/new_window.cpp app_shell)
add_gui_program(open_targets tests/open_targets.cpp app_shell)
add_test(NAME original_open_targets COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/open_targets_process.py" "$<TARGET_FILE:open_targets>")
set_tests_properties(original_open_targets PROPERTIES TIMEOUT 60)
add_test(NAME original_open_target_startup COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/open_target_startup.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(original_open_target_startup PROPERTIES TIMEOUT 90)
add_test(NAME original_new_window COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/new_window_process.py" "$<TARGET_FILE:new_window>" --scenario normal)
set_tests_properties(original_new_window PROPERTIES TIMEOUT 45)
add_test(NAME original_new_window_maximized COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/new_window_process.py" "$<TARGET_FILE:new_window>" --scenario maximized)
set_tests_properties(original_new_window_maximized PROPERTIES TIMEOUT 45 SKIP_RETURN_CODE 77)
add_editor_test(scroll_past_last_line original_scroll_past_last_line 60)
add_test(NAME original_scroll_past_last_line_lifecycle COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/scroll_past_last_line_process.py" "$<TARGET_FILE:scroll_past_last_line>")
set_tests_properties(original_scroll_past_last_line_lifecycle PROPERTIES TIMEOUT 120)
add_editor_test(menu_hierarchy original_menu_hierarchy 60)
add_editor_test(context_menu original_editor_context_menu 60)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.27")
    set_tests_properties(original_editor_context_menu PROPERTIES
        TIMEOUT_SIGNAL_NAME SIGQUIT TIMEOUT_SIGNAL_GRACE_PERIOD 5)
endif()
add_dependencies(context_menu wxnotepad_catalogs)
foreach(language zh_CN zh_TW)
    add_test(NAME original_editor_context_menu_${language} COMMAND context_menu --localized ${language})
    set_tests_properties(original_editor_context_menu_${language} PROPERTIES TIMEOUT 60)
endforeach()
if(WIN32)
    add_test(NAME native_windows_clipboard_peer_lifecycle COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/clipboard_peer_lifecycle.py" "$<TARGET_FILE:clipboard_peer>"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/clipboard-peer-lifecycle")
    set_tests_properties(native_windows_clipboard_peer_lifecycle PROPERTIES TIMEOUT 30)
endif()
add_editor_test(printing original_printing 90)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    pkg_check_modules(GTK_UNIX_PRINT REQUIRED gtk+-unix-print-3.0)
    target_include_directories(printing PRIVATE ${GTK_UNIX_PRINT_INCLUDE_DIRS})
endif()
add_editor_test(full_screen original_full_screen 60)
add_test(NAME original_full_screen_settings COMMAND full_screen)
set_tests_properties(original_full_screen_settings PROPERTIES TIMEOUT 60
    ENVIRONMENT "WXNOTEPAD_FULL_SCREEN_SETTINGS=1")
add_editor_test(date_time original_date_time_insertion 60)
add_editor_test(caret_appearance original_caret_appearance 60)
if(WIN32)
    add_test(NAME original_caret_dpi96 COMMAND caret_appearance)
    set_tests_properties(original_caret_dpi96 PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_CARET_DPI96=1")
endif()
add_editor_test(special_insert original_special_insertion 60)
add_editor_test(header_insert original_header_insertion 90)
target_compile_definitions(header_insert PRIVATE
    "HEADER_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/header_reference.tsv\"")
add_test(NAME original_header_insertion_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/header_insert_process.py" "$<TARGET_FILE:wxnotepad>"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/header_saved.tsv")
set_tests_properties(original_header_insertion_process PROPERTIES TIMEOUT 180)
target_compile_definitions(special_insert PRIVATE
    "SPECIAL_INSERT_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/special_insert_reference.tsv\""
    "SPECIAL_INSERT_STATES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/special_insert_states.tsv\""
    "SPECIAL_INSERT_SAVED=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/special_insert_saved.tsv\"")
add_test(NAME original_special_insertion_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/special_insert_process.py" "$<TARGET_FILE:wxnotepad>"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/special_insert_reference.tsv")
set_tests_properties(original_special_insertion_process PROPERTIES TIMEOUT 90)
add_editor_test(path_text original_path_text_insertion 90)
add_editor_test(read_only_file original_read_only_file 120)
add_editor_test(read_only original_read_only_mode 120)
target_compile_definitions(read_only PRIVATE
    "READ_ONLY_REFERENCE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/read_only_reference.tsv\"")
add_editor_test(url_conversion original_url_conversion 60)
if(WIN32)
    add_gui_program(base64_conversion tests/base64_conversion.cpp app_shell)
    add_test(NAME original_base64_conversion COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/windows_hang_monitor.py"
        --dump-directory "${CMAKE_BINARY_DIR}/Testing/Temporary/base64-hangs" --dump-after 45
        -- "$<TARGET_FILE:base64_conversion>")
    set_tests_properties(original_base64_conversion PROPERTIES TIMEOUT 60)
else()
    add_editor_test(base64_conversion original_base64_conversion 60)
endif()
target_compile_definitions(base64_conversion PRIVATE
    "BASE64_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/base64_reference.tsv\"")
target_compile_definitions(url_conversion PRIVATE
    "URL_REFERENCE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/url_reference_fixtures.tsv\"")
add_test(NAME original_date_time_settings COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/date_time_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(original_date_time_settings PROPERTIES TIMEOUT 90)
add_editor_test(save_cleanup original_save_cleanup 60)
add_editor_test(save_copy original_save_copy 90)
add_editor_test(save_backup original_save_backup 30)
target_sources(save_backup PRIVATE tests/completion_allocation_fault.cpp)
add_editor_test(periodic_backup original_periodic_backup 90)
add_test(NAME original_periodic_backup_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/periodic_backup_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(original_periodic_backup_process PROPERTIES TIMEOUT 180)
add_editor_test(current_encoding original_current_encoding 90)
add_test(NAME original_current_encoding_native_keys COMMAND current_encoding)
set_tests_properties(original_current_encoding_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_CURRENT_ENCODING_NATIVE_KEYS=1")
add_editor_test(file_times original_file_times 60)
add_editor_test(pad_spaces original_pad_spaces 60)
add_editor_test(align_lines original_align_lines 60)
add_editor_test(modify_lines original_modify_lines 60)
add_editor_test(line_wrap original_line_wrap 60)
add_test(NAME original_wrap_boundary_settings COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/line_wrap_process.py" "$<TARGET_FILE:line_wrap>")
set_tests_properties(original_wrap_boundary_settings PROPERTIES TIMEOUT 120)
add_test(NAME original_cleanup_settings COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/cleanup_settings_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(original_cleanup_settings PROPERTIES TIMEOUT 60)

# This test reaches feature interfaces without linking the frame or its dialogs.
add_gui_program(feature_sessions tests/feature_sessions.cpp editor_features)
target_sources(feature_sessions PRIVATE tests/document_load.cpp tests/document_files.cpp
    tests/completion_allocation_fault.cpp)
add_test(NAME feature_session_contracts COMMAND feature_sessions)
set_tests_properties(feature_session_contracts PROPERTIES TIMEOUT 30)

add_gui_program(reopen_document tests/reopen_document.cpp app_shell)
add_test(NAME reopen_current_document COMMAND reopen_document)
set_tests_properties(reopen_current_document PROPERTIES TIMEOUT 30)
add_gui_program(revert_document tests/revert_document.cpp app_shell)
add_test(NAME revert_current_document COMMAND revert_document)
set_tests_properties(revert_current_document PROPERTIES TIMEOUT 60)

add_editor_test(default_directory original_default_directory 90)
add_dependencies(default_directory wxnotepad_catalogs)
foreach(language IN ITEMS 2052 1028)
    add_test(NAME original_default_directory_${language} COMMAND default_directory ${language})
    set_tests_properties(original_default_directory_${language} PROPERTIES TIMEOUT 90)
endforeach()
add_test(NAME original_default_directory_configuration COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/default_directory_process.py" "$<TARGET_FILE:default_directory>")
set_tests_properties(original_default_directory_configuration PROPERTIES TIMEOUT 90)
add_editor_test(read_only_default original_read_only_default 60)
add_dependencies(read_only_default wxnotepad_catalogs)
add_test(NAME original_fileless_read_only COMMAND read_only_default --fileless-ro)
set_tests_properties(original_fileless_read_only PROPERTIES TIMEOUT 60)
add_test(NAME original_failed_reload_read_only COMMAND read_only_default --failed-reload)
set_tests_properties(original_failed_reload_read_only PROPERTIES TIMEOUT 60)
add_test(NAME original_failed_request_read_only COMMAND read_only_default --failed-request)
set_tests_properties(original_failed_request_read_only PROPERTIES TIMEOUT 60)
add_test(NAME original_chooser_read_only COMMAND read_only_default --chooser-open)
add_test(NAME original_chooser_encoding_read_only COMMAND read_only_default --chooser-encoding)
set_tests_properties(original_chooser_read_only original_chooser_encoding_read_only PROPERTIES TIMEOUT 60)
add_test(NAME original_read_only_default_settings COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/read_only_default_process.py" "$<TARGET_FILE:read_only_default>")
set_tests_properties(original_read_only_default_settings PROPERTIES TIMEOUT 180)
