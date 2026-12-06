add_test(NAME packaged_paste_board COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${PROJECT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
    "${PROJECT_SOURCE_DIR}/tests/paste_board_process.py" "$<TARGET_FILE:wxnotepad>"
    "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_paste_board PROPERTIES TIMEOUT 120)
add_test(NAME packaged_paste_board_routing COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${PROJECT_SOURCE_DIR}/tests/paste_board_process.py" "$<TARGET_FILE:wxnotepad>"
    "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario routing)
set_tests_properties(packaged_paste_board_routing PROPERTIES TIMEOUT 60)
foreach(language 2052 1028)
    add_test(NAME packaged_paste_board_localized_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${PROJECT_SOURCE_DIR}/tests/paste_board_process.py" "$<TARGET_FILE:wxnotepad>"
        "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario localized --language ${language})
    set_tests_properties(packaged_paste_board_localized_${language} PROPERTIES TIMEOUT 60)
endforeach()
