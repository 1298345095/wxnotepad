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
    add_test(NAME packaged_start_in_tray COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/start_in_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/start-in-tray")
elseif(WIN32)
    add_test(NAME packaged_start_in_tray COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/start_in_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/start-in-tray")
endif()
set_tests_properties(packaged_start_in_tray PROPERTIES TIMEOUT 120)
if(UNIX AND NOT APPLE)
    add_test(NAME packaged_start_in_tray_no_host COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/start_in_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/start-in-tray-no-host"
        --fallback)
    add_test(NAME packaged_start_in_tray_publication_rejected COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/tray_publication_failure.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/start_in_tray_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/start-in-tray-rejected"
        --fallback)
    set_tests_properties(packaged_start_in_tray_no_host packaged_start_in_tray_publication_rejected PROPERTIES TIMEOUT 120)
endif()

if(UNIX AND NOT APPLE)
    add_test(NAME packaged_startup_clipboard_tray COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/kde_tray_session.py" "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_clipboard_process.py" "$<TARGET_FILE:wxnotepad>"
        "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario tray)
elseif(WIN32)
    add_test(NAME packaged_startup_clipboard_tray COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_clipboard_process.py" "$<TARGET_FILE:wxnotepad>"
        "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario tray)
endif()
set_tests_properties(packaged_startup_clipboard_tray PROPERTIES TIMEOUT 120)
