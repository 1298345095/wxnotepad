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
add_test(NAME original_bar_visibility_lifecycle COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bar_visibility_process.py" "$<TARGET_FILE:bar_visibility>")
set_tests_properties(original_bar_visibility_lifecycle PROPERTIES TIMEOUT 120)
if(WIN32)
    add_test(NAME original_hidden_menu_cleanup COMMAND bar_visibility --cleanup)
    set_tests_properties(original_hidden_menu_cleanup PROPERTIES TIMEOUT 15)
endif()

if(WIN32)
    add_editor_test(native_byte_allocation native_byte_allocation_failures 60)
    target_sources(native_byte_allocation PRIVATE tests/completion_allocation_fault.cpp tests/native_byte_selection.cpp)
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
        ENVIRONMENT "WXNOTEPAD_HANG_MONITOR_EVIDENCE=${CMAKE_BINARY_DIR}/Testing/Temporary/character-info-hang-monitor;WXNOTEPAD_GUI_PROBE=$<TARGET_FILE:deps_capabilities>")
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
