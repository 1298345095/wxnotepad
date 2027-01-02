add_gui_program(observer_restart tests/observer_restart.cpp app_shell)
add_test(NAME native_observer_restart_lifetime COMMAND "$<TARGET_FILE:observer_restart>")
set_tests_properties(native_observer_restart_lifetime PROPERTIES TIMEOUT 30)

add_gui_program(observer_menu_snapshot tests/observer_menu_snapshot.cpp app_shell)
add_test(NAME native_observer_menu_snapshot_reentry COMMAND "$<TARGET_FILE:observer_menu_snapshot>")
set_tests_properties(native_observer_menu_snapshot_reentry PROPERTIES TIMEOUT 30)

add_gui_program(observer_hidden_startup tests/observer_hidden_startup.cpp app_shell)
add_test(NAME native_observer_hidden_startup COMMAND "$<TARGET_FILE:observer_hidden_startup>")
set_tests_properties(native_observer_hidden_startup PROPERTIES TIMEOUT 30)

add_gui_program(settings_unchanged_save tests/settings_unchanged_save.cpp app_shell)
add_dependencies(settings_unchanged_save wxnotepad)
add_test(NAME settings_unchanged_save_io COMMAND settings_unchanged_save)
set_tests_properties(settings_unchanged_save_io PROPERTIES TIMEOUT 30)
if(WXNOTEPAD_ENABLE_COVERAGE)
    # The 32-scenario settings I/O suite (including 4,000 recent files and
    # 1,200 window positions) reached 29-30s under CPU contention with -O0
    # coverage instrumentation. Keep the ordinary build's 30s timeout.
    set_tests_properties(settings_unchanged_save_io PROPERTIES TIMEOUT 90)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.27)
        set_tests_properties(settings_unchanged_save_io PROPERTIES TIMEOUT_SIGNAL_NAME SIGQUIT)
    endif()
endif()
add_test(NAME settings_unchanged_exit_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/settings_unchanged_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(settings_unchanged_exit_process PROPERTIES TIMEOUT 45)
add_test(NAME settings_overlapping_writes COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/settings_overlapping_writes.py" "$<TARGET_FILE:settings_unchanged_save>")
set_tests_properties(settings_overlapping_writes PROPERTIES TIMEOUT 40)

add_test(NAME packaged_paste_board COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/paste_board_process.py" "$<TARGET_FILE:wxnotepad>"
    "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_paste_board PROPERTIES TIMEOUT 120)
add_test(NAME packaged_paste_board_routing COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/paste_board_process.py" "$<TARGET_FILE:wxnotepad>"
    "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario routing)
set_tests_properties(packaged_paste_board_routing PROPERTIES TIMEOUT 60)
foreach(language 2052 1028)
    add_test(NAME packaged_paste_board_localized_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/paste_board_process.py" "$<TARGET_FILE:wxnotepad>"
        "$<TARGET_FILE:clipboard_peer>" --cmake-dir "${CMAKE_BINARY_DIR}" --scenario localized --language ${language})
    set_tests_properties(packaged_paste_board_localized_${language} PROPERTIES TIMEOUT 60)
endforeach()

foreach(scenario IN ITEMS matrix lifecycle localized)
    if(scenario STREQUAL "localized")
        set(placement_languages 2052 1028)
    else()
        set(placement_languages 1033)
    endif()
    foreach(language IN LISTS placement_languages)
        add_test(NAME original_advanced_placement_${scenario}_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/advanced_placement_process.py" "$<TARGET_FILE:wxnotepad>"
            --scenario "${scenario}" --language "${language}")
        set_tests_properties(original_advanced_placement_${scenario}_${language} PROPERTIES TIMEOUT 120)
    endforeach()
endforeach()
add_test(NAME original_advanced_placement_displays COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/managed_x11_session.py" "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/advanced_placement_process.py" "$<TARGET_FILE:wxnotepad>" --scenario displays)
set_tests_properties(original_advanced_placement_displays PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)

add_gui_program(toolbar_image tests/toolbar_image.cpp app_shell)
add_dependencies(toolbar_image wxnotepad_catalogs)
add_test(NAME original_external_toolbar_image COMMAND toolbar_image)
set_tests_properties(original_external_toolbar_image PROPERTIES TIMEOUT 60)
add_test(NAME original_external_toolbar_alpha COMMAND toolbar_image opaque)
set_tests_properties(original_external_toolbar_alpha PROPERTIES TIMEOUT 60)
add_test(NAME original_external_toolbar_short COMMAND toolbar_image short)
set_tests_properties(original_external_toolbar_short PROPERTIES TIMEOUT 60)
set(toolbar_modes default restart reordered indexed zero source24 sufficient remainder corrupt missing wrong-section environment absolute)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND toolbar_modes linked-parent missing-parent)
endif()
foreach(mode IN LISTS toolbar_modes)
    add_test(NAME original_external_toolbar_${mode} COMMAND toolbar_image ${mode})
    set_tests_properties(original_external_toolbar_${mode} PROPERTIES TIMEOUT 60)
endforeach()
foreach(language 2052 1028)
    add_test(NAME original_external_toolbar_image_${language} COMMAND toolbar_image image ${language})
    set_tests_properties(original_external_toolbar_image_${language} PROPERTIES TIMEOUT 60)
endforeach()

# #332: the actual Tools command; never automates secure-desktop UAC.
add_gui_program(run_admin tests/run_admin.cpp app_shell)
add_dependencies(run_admin wxnotepad_catalogs)
if(WIN32)
    # VM-only native failure probe; no UAC is expected. Keep this outside the
    # unattended suite because an incorrect successful Save could request UAC.
    add_gui_program(run_admin_failure tests/run_admin_failure.cpp app_shell)
endif()
add_test(NAME native_run_admin_menu_and_cancel COMMAND "$<TARGET_FILE:run_admin>")
set_tests_properties(native_run_admin_menu_and_cancel PROPERTIES TIMEOUT 30)
if(WIN32)
    add_test(NAME native_run_admin_menu_and_cancel_zh_CN COMMAND "$<TARGET_FILE:run_admin>" 2052)
    add_test(NAME native_run_admin_menu_and_cancel_zh_TW COMMAND "$<TARGET_FILE:run_admin>" 1028)
    set_tests_properties(native_run_admin_menu_and_cancel_zh_CN native_run_admin_menu_and_cancel_zh_TW
        PROPERTIES TIMEOUT 30)
    add_test(NAME native_run_admin_medium_cannot_acknowledge COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_admin_ready_process.py" "$<TARGET_FILE:wxnotepad>")
    set_tests_properties(native_run_admin_medium_cannot_acknowledge PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
endif()

if(WIN32)
    add_gui_program(system_integration tests/system_integration.cpp app_shell)
    add_test(NAME original_system_integration_dialog COMMAND system_integration)
    set_tests_properties(original_system_integration_dialog PROPERTIES TIMEOUT 30)
    foreach(language IN ITEMS 1033 2052 1028)
        add_test(NAME original_system_integration_cancel_${language}
            COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/system_integration_process.py"
                "$<TARGET_FILE:wxnotepad>" "${CMAKE_BINARY_DIR}/Testing/Temporary/system-integration/${language}"
                cancel --language ${language} --unique-evidence)
        set_tests_properties(original_system_integration_cancel_${language} PROPERTIES TIMEOUT 60
            ENVIRONMENT "WXNOTEPAD_INTEGRATION_TEST_VM=1")
    endforeach()
    add_test(NAME original_notepad_replacement_open
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/notepad_replacement_process.py"
            "$<TARGET_FILE:wxnotepad>")
    set_tests_properties(original_notepad_replacement_open PROPERTIES TIMEOUT 60)
    foreach(verb IN ITEMS p pt)
        add_test(NAME original_notepad_replacement_print_${verb}_unavailable
            COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/notepad_replacement_process.py"
                "$<TARGET_FILE:wxnotepad>" /${verb})
        set_tests_properties(original_notepad_replacement_print_${verb}_unavailable PROPERTIES TIMEOUT 30)
    endforeach()
endif()

add_gui_program(ime_settings tests/ime_settings.cpp app_shell)
add_dependencies(ime_settings wxnotepad_catalogs)
if(WIN32)
    add_gui_program(ime_interaction tests/ime_interaction.cpp app_shell)
endif()
foreach(language 1033 2052 1028)
    add_test(NAME native_ime_settings_${language} COMMAND "$<TARGET_FILE:ime_settings>" 1 toggle exit ${language})
    set_tests_properties(native_ime_settings_${language} PROPERTIES TIMEOUT 30)
endforeach()
if(WIN32)
    foreach(language en zh_CN zh_TW)
        add_test(NAME native_ime_settings_lifecycle_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/ime_settings_process.py" "$<TARGET_FILE:wxnotepad>" --language ${language})
        set_tests_properties(native_ime_settings_lifecycle_${language} PROPERTIES TIMEOUT 90)
    endforeach()
    foreach(technology 0 1)
        foreach(inline_mode 0 1)
            add_test(NAME windows_ime_interaction_${technology}_${inline_mode}
                COMMAND "$<TARGET_FILE:ime_interaction>" ${technology} ${inline_mode})
            set_tests_properties(windows_ime_interaction_${technology}_${inline_mode} PROPERTIES
                TIMEOUT 60 SKIP_RETURN_CODE 77)
        endforeach()
    endforeach()
endif()

add_gui_program(reload_file_variables tests/reload_file_variables.cpp app_shell)
add_dependencies(reload_file_variables wxnotepad_catalogs)
add_test(NAME approved_reload_file_variables COMMAND reload_file_variables)
set_tests_properties(approved_reload_file_variables PROPERTIES TIMEOUT 90)
foreach(flags 00 01 10)
    add_test(NAME approved_reload_file_variables_flags_${flags} COMMAND reload_file_variables ${flags})
    set_tests_properties(approved_reload_file_variables_flags_${flags} PROPERTIES TIMEOUT 90)
endforeach()
foreach(language 2052 1028)
    add_test(NAME approved_reload_file_variables_${language} COMMAND reload_file_variables 11 ${language})
    set_tests_properties(approved_reload_file_variables_${language} PROPERTIES TIMEOUT 90)
endforeach()

if(WIN32)
    add_gui_program(ime_mode_change tests/ime_mode_change.cpp app_shell)
    add_dependencies(ime_mode_change wxnotepad_catalogs)
    foreach(technology 0 1)
        foreach(inline_mode 0 1)
            add_test(NAME windows_ime_mode_change_${technology}_${inline_mode}
                COMMAND "$<TARGET_FILE:ime_mode_change>" ${technology} ${inline_mode} 1033)
            set_tests_properties(windows_ime_mode_change_${technology}_${inline_mode} PROPERTIES
                TIMEOUT 60 SKIP_RETURN_CODE 77)
        endforeach()
    endforeach()
    foreach(language 2052 1028)
        add_test(NAME windows_ime_mode_change_${language} COMMAND "$<TARGET_FILE:ime_mode_change>" 0 1 ${language})
        set_tests_properties(windows_ime_mode_change_${language} PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
    endforeach()

    add_test(NAME startup_notepad_replacement_print_pt_missing
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_printing_process.py"
            "$<TARGET_FILE:wxnotepad>" "${CMAKE_BINARY_DIR}/Testing/Temporary/startup-printing/pt-missing"
            --case pt-missing --unique-evidence)
    set_tests_properties(startup_notepad_replacement_print_pt_missing PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
    add_test(NAME startup_notepad_replacement_print_pt_unknown
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_printing_process.py"
            "$<TARGET_FILE:wxnotepad>" "${CMAKE_BINARY_DIR}/Testing/Temporary/startup-printing/pt-unknown"
            --case pt-unknown --unique-evidence)
    set_tests_properties(startup_notepad_replacement_print_pt_unknown PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
    add_test(NAME startup_notepad_replacement_print_missing_file
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_printing_process.py"
            "$<TARGET_FILE:wxnotepad>" "${CMAKE_BINARY_DIR}/Testing/Temporary/startup-printing/file-missing"
            --case file-missing --unique-evidence)
    set_tests_properties(startup_notepad_replacement_print_missing_file PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
    foreach(case IN ITEMS pt-three-empty pt-five p-missing read-failure)
        string(REPLACE "-" "_" test_suffix "${case}")
        add_test(NAME startup_notepad_replacement_print_${test_suffix}
            COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_printing_process.py"
                "$<TARGET_FILE:wxnotepad>" "${CMAKE_BINARY_DIR}/Testing/Temporary/startup-printing/${case}"
                --case "${case}" --unique-evidence)
        set_tests_properties(startup_notepad_replacement_print_${test_suffix} PROPERTIES TIMEOUT 60
            ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
    endforeach()
    foreach(language IN ITEMS 2052 1028)
        foreach(case IN ITEMS pt-missing pt-unknown)
            string(REPLACE "-" "_" test_suffix "${case}")
            add_test(NAME startup_notepad_replacement_print_${test_suffix}_${language}
                COMMAND "${Python3_EXECUTABLE}" -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_printing_process.py"
                    "$<TARGET_FILE:wxnotepad>" "${CMAKE_BINARY_DIR}/Testing/Temporary/startup-printing/${case}-${language}"
                    --case "${case}" --language "${language}" --unique-evidence)
            set_tests_properties(startup_notepad_replacement_print_${test_suffix}_${language} PROPERTIES TIMEOUT 60
                ENVIRONMENT "WXNOTEPAD_STARTUP_PRINT_TEST_VM=1")
        endforeach()
    endforeach()
endif()
