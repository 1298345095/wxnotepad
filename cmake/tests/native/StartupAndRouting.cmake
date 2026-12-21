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
