function(add_editor_test target test_name timeout)
    add_gui_program(${target} tests/${target}.cpp app_shell)
    add_test(NAME ${test_name} COMMAND ${target})
    set_tests_properties(${test_name} PROPERTIES TIMEOUT ${timeout})
endfunction()

# CTest order determines runner partitions and ordering within display sessions.
# Include these groups in their existing order and append new tests at the end.
include("${CMAKE_CURRENT_LIST_DIR}/tests/Process.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tests/Application.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tests/Editor.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tests/SyntaxAndSearch.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tests/NativeRegressions.cmake")
add_editor_test(large_file_mode original_large_file_mode 90)
add_test(NAME original_large_file_mode_measurement COMMAND large_file_mode)
set_tests_properties(original_large_file_mode_measurement PROPERTIES TIMEOUT 120
    ENVIRONMENT "WXNOTEPAD_LARGE_MODE_MEASURE=1")
add_editor_test(search_select_all original_search_select_all 30)
add_dependencies(search_select_all wxnotepad_catalogs)
add_test(NAME original_search_select_all_zh_CN COMMAND search_select_all 2052)
add_test(NAME original_search_select_all_zh_TW COMMAND search_select_all 1028)
set_tests_properties(original_search_select_all_zh_CN original_search_select_all_zh_TW PROPERTIES TIMEOUT 30)
add_editor_test(search_history original_search_history 30)
add_gui_program(search_history_settings tests/search_history_settings.cpp app_shell)
add_test(NAME original_search_history_settings COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/search_history_settings_process.py" "$<TARGET_FILE:search_history_settings>")
set_tests_properties(original_search_history_settings PROPERTIES TIMEOUT 120)
add_editor_test(search_engine_options original_search_engine_options 30)
add_gui_program(search_engine_settings tests/search_engine_settings.cpp app_shell)
add_test(NAME original_search_engine_settings COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/search_engine_settings_process.py" "$<TARGET_FILE:search_engine_settings>")
set_tests_properties(original_search_engine_settings PROPERTIES TIMEOUT 90)
add_gui_program(search_appearance tests/search_appearance.cpp app_shell)
add_test(NAME original_search_appearance COMMAND search_appearance)
set_tests_properties(original_search_appearance PROPERTIES TIMEOUT 60)
add_test(NAME original_search_dialog_transparency COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/composited_x11_session.py" "$<TARGET_FILE:search_appearance>" transparency)
set_tests_properties(original_search_dialog_transparency PROPERTIES TIMEOUT 60)
foreach(opacity_alpha "0;0" "75;191" "100;255" "-1;191" "default;191")
    list(GET opacity_alpha 0 opacity)
    list(GET opacity_alpha 1 alpha)
    add_test(NAME original_search_dialog_opacity_${opacity} COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/composited_x11_session.py" "$<TARGET_FILE:search_appearance>" transparency ${opacity} ${alpha})
    set_tests_properties(original_search_dialog_opacity_${opacity} PROPERTIES TIMEOUT 60)
endforeach()
add_dependencies(search_appearance wxnotepad_catalogs)
foreach(language 2052 1028)
    add_test(NAME original_search_appearance_${language} COMMAND search_appearance appearance 75 191 ${language})
    set_tests_properties(original_search_appearance_${language} PROPERTIES TIMEOUT 60)
endforeach()
if(UNIX)
    add_test(NAME original_search_dialog_appearance_unavailable COMMAND search_appearance unavailable)
    set_tests_properties(original_search_dialog_appearance_unavailable PROPERTIES TIMEOUT 60)
endif()
add_gui_program(search_dialog_position tests/search_dialog_position.cpp app_shell)
add_test(NAME original_search_dialog_position COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/search_dialog_position_process.py" "$<TARGET_FILE:search_dialog_position>")
set_tests_properties(original_search_dialog_position PROPERTIES TIMEOUT 90)
if(WIN32)
    add_editor_test(theme_checkbox_state native_theme_checkbox_state 30)
endif()

add_gui_program(bug_report_editing tests/bug_report_editing.cpp app_shell)
foreach(scenario case rtf-tabs rtf-background colours)
    add_test(NAME native_bug_regression_${scenario} COMMAND bug_report_editing ${scenario})
    set_tests_properties(native_bug_regression_${scenario} PROPERTIES TIMEOUT 30)
endforeach()
if(UNIX)
    add_gui_program(bug_report_files tests/bug_report_files.cpp app_shell)
    foreach(scenario links permissions watch)
        add_test(NAME native_bug_regression_${scenario} COMMAND bug_report_files ${scenario})
        set_tests_properties(native_bug_regression_${scenario} PROPERTIES TIMEOUT 30)
    endforeach()
    add_gui_program(bug_report_expression tests/bug_report_expression.cpp app_shell)
    foreach(scenario eval stringify exception)
        add_test(NAME native_expression_timeout_${scenario} COMMAND bug_report_expression ${scenario})
        set_tests_properties(native_expression_timeout_${scenario} PROPERTIES TIMEOUT 10)
    endforeach()
    add_gui_program(drag_close_lifetime tests/drag_close_lifetime.cpp app_shell)
    add_test(NAME native_drag_close_lifetime COMMAND drag_close_lifetime)
    add_test(NAME native_drag_close_cancel_control COMMAND drag_close_lifetime cancel)
    set_tests_properties(native_drag_close_lifetime native_drag_close_cancel_control
        PROPERTIES TIMEOUT 15 SKIP_RETURN_CODE 77)
endif()

add_gui_program(delete_menu tests/delete_menu.cpp app_shell)
add_dependencies(delete_menu wxnotepad_catalogs)
foreach(language IN ITEMS 1033 2052 1028)
    add_test(NAME original_delete_menu_${language} COMMAND delete_menu ${language})
    set_tests_properties(original_delete_menu_${language} PROPERTIES TIMEOUT 90)
endforeach()

add_editor_test(update_timestamps original_update_timestamps 60)
add_dependencies(update_timestamps wxnotepad_catalogs)
foreach(language zh_CN zh_TW)
    add_test(NAME original_update_timestamps_${language} COMMAND update_timestamps --localized ${language})
    set_tests_properties(original_update_timestamps_${language} PROPERTIES TIMEOUT 60)
endforeach()

# Register in the final subdirectory to preserve existing CTest order.
add_gui_program(observer_restart tests/observer_restart.cpp app_shell)
add_subdirectory(tests/observer_restart)

# Append the new regression without changing existing runner partitions.
add_gui_program(observer_menu_snapshot tests/observer_menu_snapshot.cpp app_shell)
add_subdirectory(tests/observer_menu_snapshot)

add_gui_program(observer_hidden_startup tests/observer_hidden_startup.cpp app_shell)
add_subdirectory(tests/observer_hidden_startup)

add_gui_program(settings_unchanged_save tests/settings_unchanged_save.cpp app_shell)
add_dependencies(settings_unchanged_save wxnotepad)
add_subdirectory(tests/settings_unchanged_save)

# Keep all existing case names and runner partitions before Paste Board.
add_subdirectory(tests/paste_board)

add_subdirectory(tests/advanced_placement)

add_gui_program(toolbar_image tests/toolbar_image.cpp app_shell)
add_dependencies(toolbar_image wxnotepad_catalogs)
add_subdirectory(tests/toolbar_image)

if(WIN32)
    add_editor_test(system_integration original_system_integration_dialog 30)
endif()

if(WIN32)
    foreach(language IN ITEMS 1033 2052 1028)
        add_test(NAME original_system_integration_cancel_${language}
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/system_integration_process.py"
                "$<TARGET_FILE:wxnotepad>" "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/system-integration/${language}"
                cancel --language ${language} --unique-evidence)
        set_tests_properties(original_system_integration_cancel_${language} PROPERTIES TIMEOUT 60
            ENVIRONMENT "WXNOTEPAD_INTEGRATION_TEST_VM=1")
    endforeach()
    add_test(NAME original_notepad_replacement_open
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/notepad_replacement_process.py"
            "$<TARGET_FILE:wxnotepad>")
    set_tests_properties(original_notepad_replacement_open PROPERTIES TIMEOUT 60)
endif()

if(WIN32)
    foreach(verb IN ITEMS p pt)
        add_test(NAME original_notepad_replacement_print_${verb}_unavailable
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/notepad_replacement_process.py"
                "$<TARGET_FILE:wxnotepad>" /${verb})
        set_tests_properties(original_notepad_replacement_print_${verb}_unavailable PROPERTIES TIMEOUT 30)
    endforeach()
endif()
