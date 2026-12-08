# Append this subdirectory after all existing CTest registrations.
if(WIN32)
    add_executable(editor_rtl_dwrite "${PROJECT_SOURCE_DIR}/tests/reference_capture/editor_rtl_dwrite.cpp")
    target_link_libraries(editor_rtl_dwrite PRIVATE dwrite gdi32)
    if(MSVC)
        target_compile_options(editor_rtl_dwrite PRIVATE /utf-8)
    endif()
    add_test(NAME packaged_editor_rtl_startup
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${PROJECT_SOURCE_DIR}/tests/editor_rtl_startup.py"
            "$<TARGET_FILE:wxnotepad>" --reference "$<TARGET_FILE:editor_rtl_dwrite>"
            --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-startup")
    set_tests_properties(packaged_editor_rtl_startup PROPERTIES TIMEOUT 90)
endif()

# New GDI entry slice; keep every earlier registration and property unchanged.
if(WIN32)
    add_test(NAME packaged_editor_rtl_gdi_restore_entry
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${PROJECT_SOURCE_DIR}/tests/editor_rtl_gdi.py"
            "$<TARGET_FILE:wxnotepad>" --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-gdi-entry")
    set_tests_properties(packaged_editor_rtl_gdi_restore_entry PROPERTIES TIMEOUT 90)
endif()

# Independent GDI geometry slice; retain all previous test registrations verbatim.
if(WIN32)
    add_executable(editor_rtl_gdi "${PROJECT_SOURCE_DIR}/tests/reference_capture/editor_rtl_gdi.cpp")
    target_link_libraries(editor_rtl_gdi PRIVATE user32 gdi32)
    target_compile_definitions(editor_rtl_gdi PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    if(MSVC)
        target_compile_options(editor_rtl_gdi PRIVATE /utf-8)
    endif()
    add_test(NAME packaged_editor_rtl_gdi_geometry
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${PROJECT_SOURCE_DIR}/tests/editor_rtl_gdi_geometry.py"
            "$<TARGET_FILE:wxnotepad>" --reference "$<TARGET_FILE:editor_rtl_gdi>"
            --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-gdi-geometry")
    set_tests_properties(packaged_editor_rtl_gdi_geometry PROPERTIES TIMEOUT 90)
endif()

# Runtime preference isolation; preserve all earlier registrations and properties.
if(WIN32)
    add_test(NAME packaged_editor_rtl_runtime_preferences
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${PROJECT_SOURCE_DIR}/tests/editor_rtl_runtime_preferences.py"
            "$<TARGET_FILE:wxnotepad>" --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-runtime-preferences")
    set_tests_properties(packaged_editor_rtl_runtime_preferences PROPERTIES TIMEOUT 90)
endif()

# One explicit Save Now / actual Tools Restart preference flow.
if(WIN32)
    add_test(NAME packaged_editor_rtl_saved_preferences
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${PROJECT_SOURCE_DIR}/tests/editor_rtl_saved_preferences.py"
            "$<TARGET_FILE:wxnotepad>" --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-saved-preferences")
    set_tests_properties(packaged_editor_rtl_saved_preferences PROPERTIES TIMEOUT 90)
endif()

# One fixed mixed-text compatibility scenario; keep previous registrations unchanged.
if(WIN32)
    add_test(NAME packaged_editor_rtl_dwrite_modes
        COMMAND "${Python3_EXECUTABLE}" -X utf8 "${PROJECT_SOURCE_DIR}/tests/editor_rtl_dwrite_modes.py"
            "$<TARGET_FILE:wxnotepad>" --reference "$<TARGET_FILE:editor_rtl_dwrite>"
            --cmake-dir "${CMAKE_BINARY_DIR}"
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/editor-rtl-dwrite-modes")
    set_tests_properties(packaged_editor_rtl_dwrite_modes PROPERTIES TIMEOUT 90)
endif()
