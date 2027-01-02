if(UNIX AND NOT APPLE)
    add_test(NAME native_clipboard_peer_readiness COMMAND clipboard_smoke)
    set_tests_properties(native_clipboard_peer_readiness PROPERTIES TIMEOUT 30
        ENVIRONMENT "WXNOTEPAD_CLIPBOARD_SHAPES=readiness;WXNOTEPAD_CLIPBOARD_DEFER_PEER_RENDER=1;WXNOTEPAD_CLIPBOARD_DEFER_PEER_FOCUS_CLAIM=1")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_executable(bit_intrinsics tests/bit_intrinsics.cpp)
    target_include_directories(bit_intrinsics PRIVATE src)
    add_test(NAME original_32bit_bit_intrinsics COMMAND bit_intrinsics)
    add_executable(steady_stopwatch tests/steady_stopwatch.cpp)
    target_link_options(steady_stopwatch PRIVATE -Wl,--wrap=clock_gettime -Wl,--wrap=gettimeofday)
    add_test(NAME native_monotonic_wait_clock COMMAND steady_stopwatch)
    set_tests_properties(native_monotonic_wait_clock PROPERTIES TIMEOUT 30)
endif()
if(UNIX AND NOT APPLE)
    add_test(NAME native_file_accept_retry COMMAND syntax_markup)
    set_tests_properties(native_file_accept_retry PROPERTIES TIMEOUT 30
        ENVIRONMENT "WXNOTEPAD_TEST_BLOCK_FILE_ACCEPT=1")
    add_test(NAME native_file_selection_retry COMMAND western_encoding)
    set_tests_properties(native_file_selection_retry PROPERTIES TIMEOUT 30
        ENVIRONMENT "WXNOTEPAD_TEST_LOSE_FILE_SELECTION=1;WXNOTEPAD_WESTERN_NATIVE_KEYS=1")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.27")
        set_tests_properties(native_file_accept_retry native_file_selection_retry PROPERTIES
            TIMEOUT_SIGNAL_NAME SIGQUIT TIMEOUT_SIGNAL_GRACE_PERIOD 5)
    endif()
endif()
if(WIN32)
    add_gui_program(native_directwrite tests/native_directwrite.cpp app_shell)
    target_include_directories(native_directwrite PRIVATE src/editor/platform
        "${NOTEPAD4_SOURCE}/scintilla/win32" "${NOTEPAD4_SOURCE}/scintilla/src"
        "${NOTEPAD4_SOURCE}/scintilla/lexlib")
    target_compile_definitions(native_directwrite PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
    add_test(NAME native_directwrite_original_metrics_and_raster COMMAND native_directwrite)
    # The oracle requires unmodified native DWrite parameters; MacType honors
    # this process-local exclusion, without changing the user's desktop profile.
    set_tests_properties(native_directwrite_original_metrics_and_raster PROPERTIES TIMEOUT 90
        ENVIRONMENT "MACTYPE_FORCE_EXCLUDE=1")
    # Replace only the OS contrast query in this test's copy of the production
    # adapter. Native targets/fonts/raster and the pinned oracle remain real.
    add_gui_program(native_directwrite_contrast tests/native_directwrite.cpp app_shell)
    target_sources(native_directwrite_contrast PRIVATE tests/directwrite_contrast_surface.cpp)
    target_include_directories(native_directwrite_contrast PRIVATE src/editor/platform
        "${NOTEPAD4_SOURCE}/scintilla/win32" "${NOTEPAD4_SOURCE}/scintilla/src"
        "${NOTEPAD4_SOURCE}/scintilla/lexlib" "${directwrite_generated}")
    target_compile_definitions(native_directwrite_contrast PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00
        WXNOTEPAD_TEST_CLEARTYPE_CONTRAST)
    add_test(NAME native_directwrite_original_custom_contrast COMMAND native_directwrite_contrast)
    set_tests_properties(native_directwrite_original_custom_contrast PROPERTIES TIMEOUT 90
        ENVIRONMENT "MACTYPE_FORCE_EXCLUDE=1")

    foreach(probe wrap_resize caret_appearance auto_insertion automatic_completion completion_popup
                  unicode_controls color_calltip)
        add_gui_program(directwrite_${probe} tests/${probe}.cpp app_shell)
        target_compile_definitions(directwrite_${probe} PRIVATE WXNOTEPAD_TEST_DIRECTWRITE)
    endforeach()
    add_test(NAME native_directwrite_wrapped_resize COMMAND directwrite_wrap_resize)
    set_tests_properties(native_directwrite_wrapped_resize PROPERTIES TIMEOUT 120)
    add_test(NAME native_directwrite_caret_appearance COMMAND directwrite_caret_appearance)
    set_tests_properties(native_directwrite_caret_appearance PROPERTIES TIMEOUT 60)
    add_test(NAME native_directwrite_caret_dpi96 COMMAND directwrite_caret_appearance)
    set_tests_properties(native_directwrite_caret_dpi96 PROPERTIES TIMEOUT 60 ENVIRONMENT "WXNOTEPAD_CARET_DPI96=1")
    add_test(NAME native_directwrite_unicode_controls COMMAND directwrite_unicode_controls)
    set_tests_properties(native_directwrite_unicode_controls PROPERTIES TIMEOUT 60)
    add_test(NAME native_directwrite_unicode_controls_dpi96 COMMAND directwrite_unicode_controls)
    set_tests_properties(native_directwrite_unicode_controls_dpi96 PROPERTIES TIMEOUT 60
        ENVIRONMENT "WXNOTEPAD_UNICODE_DPI96=1")
    add_test(NAME native_directwrite_auto_insertion COMMAND directwrite_auto_insertion)
    set_tests_properties(native_directwrite_auto_insertion PROPERTIES TIMEOUT 90)
    add_test(NAME native_directwrite_automatic_completion COMMAND directwrite_automatic_completion)
    set_tests_properties(native_directwrite_automatic_completion PROPERTIES TIMEOUT 120)
    add_test(NAME native_directwrite_completion_popup COMMAND directwrite_completion_popup)
    set_tests_properties(native_directwrite_completion_popup PROPERTIES TIMEOUT 60)
    add_test(NAME native_directwrite_color_calltip COMMAND directwrite_color_calltip)
    set_tests_properties(native_directwrite_color_calltip PROPERTIES TIMEOUT 90)
    add_gui_program(native_gdi_resize_viewport tests/native_resize_viewport.cpp app_shell)
    target_compile_definitions(native_gdi_resize_viewport PRIVATE WXNOTEPAD_TEST_GDI)
    add_test(NAME native_gdi_original_resize_viewport COMMAND native_gdi_resize_viewport)
    set_tests_properties(native_gdi_original_resize_viewport PROPERTIES TIMEOUT 120)
    add_gui_program(native_resize_viewport tests/native_resize_viewport.cpp app_shell)
    add_test(NAME native_directwrite_original_resize_viewport COMMAND native_resize_viewport)
    set_tests_properties(native_directwrite_original_resize_viewport PROPERTIES TIMEOUT 120)
    add_gui_program(native_renderer tests/native_renderer.cpp editor_runtime)
    add_test(NAME native_renderer_commands COMMAND native_renderer)
    set_tests_properties(native_renderer_commands PROPERTIES TIMEOUT 60)
endif()

add_editor_test(default_fonts original_default_fonts 60)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.27")
    # Preserve the original 60-second guard and retain a stack through the core collector.
    set_tests_properties(original_default_fonts PROPERTIES
        TIMEOUT_SIGNAL_NAME SIGQUIT TIMEOUT_SIGNAL_GRACE_PERIOD 5)
endif()
if(WIN32)
    target_link_libraries(default_fonts PRIVATE imm32)
    add_test(NAME original_default_fonts_gdi COMMAND default_fonts)
    set_tests_properties(original_default_fonts_gdi PROPERTIES TIMEOUT 60 ENVIRONMENT "WXNOTEPAD_DEFAULT_FONTS_GDI=1")
endif()
add_test(NAME original_default_fonts_lifecycle COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/default_fonts_process.py" "$<TARGET_FILE:default_fonts>")
set_tests_properties(original_default_fonts_lifecycle PROPERTIES TIMEOUT 180)
add_editor_test(rendering_settings original_rendering_settings_menu 60)
if(WIN32)
    target_link_libraries(rendering_settings PRIVATE imm32)
endif()
add_test(NAME original_rendering_settings_lifecycle COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/rendering_settings_process.py" "$<TARGET_FILE:rendering_settings>")
set_tests_properties(original_rendering_settings_lifecycle PROPERTIES TIMEOUT 120)
