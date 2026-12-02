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
