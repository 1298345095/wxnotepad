add_gui_program(always_on_top tests/always_on_top.cpp app_shell)
add_gui_program(window_transparency tests/window_transparency.cpp app_shell)
add_dependencies(window_transparency wxnotepad_catalogs)
foreach(language 1033 2052 1028)
    add_test(NAME original_window_transparency_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/composited_x11_session.py" "$<TARGET_FILE:window_transparency>" ${language} full)
    set_tests_properties(original_window_transparency_${language} PROPERTIES TIMEOUT 60)
endforeach()
add_dependencies(always_on_top wxnotepad_catalogs)
if(UNIX)
    add_test(NAME original_window_transparency_unavailable COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:window_transparency>" 1033 unavailable)
    set_tests_properties(original_window_transparency_unavailable PROPERTIES TIMEOUT 60)
endif()
foreach(language 1033 2052 1028)
    add_test(NAME original_always_on_top_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:always_on_top>" ${language})
    set_tests_properties(original_always_on_top_${language} PROPERTIES TIMEOUT 60)
endforeach()
add_test(NAME packaged_always_on_top COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/always_on_top_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_always_on_top PROPERTIES TIMEOUT 120)
add_test(NAME packaged_always_on_top_lifecycle COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/always_on_top_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario lifecycle)
set_tests_properties(packaged_always_on_top_lifecycle PROPERTIES TIMEOUT 120)
if(UNIX)
    add_test(NAME packaged_always_on_top_installed COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/always_on_top_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --installed)
    set_tests_properties(packaged_always_on_top_installed PROPERTIES TIMEOUT 120)
    add_test(NAME native_managed_x11_readiness COMMAND "${Python3_EXECUTABLE}" -X utf8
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
    "CODE_FORMAT_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/code_format_reference.tsv\""
    "CODE_FORMAT_FILES_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/code_format_files_reference.tsv\"")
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
add_test(NAME original_window_position COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:window_position>")
set_tests_properties(original_window_position PROPERTIES TIMEOUT 60)
add_test(NAME original_window_position_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_position_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(original_window_position_process PROPERTIES TIMEOUT 90)
add_test(NAME original_window_position_displays COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/window_position_displays.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(original_window_position_displays PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_gui_program(window_position_geometry tests/window_position_geometry.cpp app_shell)
    target_link_options(window_position_geometry PRIVATE -Wl,--wrap=gdk_window_get_frame_extents)
    add_test(NAME native_window_position_geometry COMMAND "${Python3_EXECUTABLE}" -X utf8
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
    "WIDTH_KANA_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/width_kana_reference.tsv\""
    "WIDTH_KANA_STATES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/width_kana_states.tsv\"")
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
