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
    add_test(NAME native_minimize_to_tray_kde COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" host)
    set_tests_properties(native_minimize_to_tray_kde PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_menu COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" menu)
    set_tests_properties(native_minimize_to_tray_kde_menu PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_lifecycle COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" lifecycle)
    set_tests_properties(native_minimize_to_tray_kde_lifecycle PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_host_loss COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" hostloss)
    set_tests_properties(native_minimize_to_tray_kde_host_loss PROPERTIES TIMEOUT 60)
    add_test(NAME packaged_minimize_to_tray_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/minimize_to_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/tray-process")
    set_tests_properties(packaged_minimize_to_tray_process PROPERTIES TIMEOUT 120)
    add_test(NAME native_minimize_to_tray_no_host COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "$<TARGET_FILE:minimize_to_tray>" nohost)
    set_tests_properties(native_minimize_to_tray_no_host PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_publication_rejected COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/tray_publication_failure.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" rejected)
    set_tests_properties(native_minimize_to_tray_publication_rejected PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_rendered_icon COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" native)
    set_tests_properties(native_minimize_to_tray_kde_rendered_icon PROPERTIES TIMEOUT 60)
    add_test(NAME native_minimize_to_tray_kde_rendered_menu COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" nativemenu)
    set_tests_properties(native_minimize_to_tray_kde_rendered_menu PROPERTIES TIMEOUT 60)
    foreach(language 2052 1028)
        add_test(NAME native_minimize_to_tray_kde_menu_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "$<TARGET_FILE:minimize_to_tray>" menu ${language})
        set_tests_properties(native_minimize_to_tray_kde_menu_${language} PROPERTIES TIMEOUT 60)
    endforeach()
elseif(WIN32)
    add_test(NAME native_minimize_to_tray_windows COMMAND minimize_to_tray native)
    set_tests_properties(native_minimize_to_tray_windows PROPERTIES TIMEOUT 60)
    add_test(NAME packaged_minimize_to_tray_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/minimize_to_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/tray-process")
    set_tests_properties(packaged_minimize_to_tray_process PROPERTIES TIMEOUT 120)
endif()
