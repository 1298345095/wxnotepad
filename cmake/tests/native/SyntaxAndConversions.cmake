# Original Swift and Zig complete scheme/operation parity.
add_editor_test(syntax_swift_zig original_swift_zig_schemes 90)
set(swift_zig_references
    "SWIFT_ZIG_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/swift_zig_reference.tsv\""
    "SWIFT_ZIG_OPERATIONS_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/swift_zig_operations_reference.tsv\"")
target_compile_definitions(syntax_swift_zig PRIVATE ${swift_zig_references})
if(WIN32)
    add_test(NAME original_swift_zig_dpi96 COMMAND syntax_swift_zig)
    set_tests_properties(original_swift_zig_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SWIFT_ZIG_DPI96=1")
    add_gui_program(directwrite_swift_zig tests/syntax_swift_zig.cpp app_shell)
    target_compile_definitions(directwrite_swift_zig PRIVATE WXNOTEPAD_TEST_DIRECTWRITE ${swift_zig_references})
    add_test(NAME original_swift_zig_directwrite COMMAND directwrite_swift_zig)
    set_tests_properties(original_swift_zig_directwrite PROPERTIES TIMEOUT 90)
    add_test(NAME original_swift_zig_directwrite_dpi96 COMMAND directwrite_swift_zig)
    set_tests_properties(original_swift_zig_directwrite_dpi96 PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SWIFT_ZIG_DPI96=1")
else()
    add_test(NAME original_swift_zig_scale2 COMMAND syntax_swift_zig)
    set_tests_properties(original_swift_zig_scale2 PROPERTIES TIMEOUT 90
        ENVIRONMENT "GDK_SCALE=2;GDK_DPI_SCALE=1")
endif()
add_test(NAME original_swift_zig_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/swift_zig_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/swift-zig-process")
set_tests_properties(original_swift_zig_process PROPERTIES TIMEOUT 180)
if(WIN32)
    add_test(NAME original_swift_zig_process_gdi COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/swift_zig_process.py" "$<TARGET_FILE:wxnotepad>" --gdi
        --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/swift-zig-process-gdi")
    set_tests_properties(original_swift_zig_process_gdi PROPERTIES TIMEOUT 180)
endif()

add_editor_test(single_byte_encoding original_single_byte_encoding 90)
target_compile_definitions(single_byte_encoding PRIVATE
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_303\"")
add_test(NAME original_single_byte_native_keys COMMAND single_byte_encoding)
set_tests_properties(original_single_byte_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_single_byte_localized_${language} COMMAND single_byte_encoding)
    set_tests_properties(original_single_byte_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()
add_dependencies(single_byte_encoding wxnotepad_catalogs)
add_test(NAME original_single_byte_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/single_byte_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/single-byte-process")
set_tests_properties(original_single_byte_process PROPERTIES TIMEOUT 90)

add_test(NAME packaged_evaluate_expression COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/calculate_expression_packaged.py" "$<TARGET_FILE:wxnotepad>"
    --cmake "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/evaluation-package" --evaluate)
set_tests_properties(packaged_evaluate_expression PROPERTIES TIMEOUT 180)

add_editor_test(chinese_conversion original_chinese_conversion 60)
target_compile_definitions(chinese_conversion PRIVATE
    "CHINESE_STATE_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/chinese_reference.tsv\""
    "CHINESE_FILE_REFERENCE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/chinese_files_reference.tsv\"")
add_test(NAME packaged_chinese_conversion COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/chinese_conversion_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/chinese-conversion-package")
set_tests_properties(packaged_chinese_conversion PROPERTIES TIMEOUT 180)

add_editor_test(full_catalog_detection original_full_catalog_detection 30)

add_gui_program(syntax_all_schemes tests/syntax_all_schemes.cpp app_shell)
target_compile_definitions(syntax_all_schemes PRIVATE
    "ALL_SCHEMES_REFERENCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data\"")
foreach(group RANGE 0 5)
    add_test(NAME original_all_schemes_${group} COMMAND syntax_all_schemes ${group})
    set_tests_properties(original_all_schemes_${group} PROPERTIES TIMEOUT 60)
endforeach()

add_editor_test(all_scheme_comments original_all_scheme_comments 60)

add_editor_test(assembly_comment_preferences original_assembly_comment_preferences 60)

add_test(NAME original_scheme_added_base_filter_reachability_1 COMMAND syntax_save)
set_tests_properties(original_scheme_added_base_filter_reachability_1 PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_BASE_FILTER_REACHABILITY=1;WXNOTEPAD_BASE_FILTER_GROUP=added-first")
add_test(NAME original_scheme_added_base_filter_reachability_2 COMMAND syntax_save)
set_tests_properties(original_scheme_added_base_filter_reachability_2 PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_BASE_FILTER_REACHABILITY=1;WXNOTEPAD_BASE_FILTER_GROUP=added-second")

add_editor_test(latex_input_method original_latex_input_method 60)
add_test(NAME original_latex_input_settings_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/latex_input_settings_process.py" "$<TARGET_FILE:wxnotepad>")
set_tests_properties(original_latex_input_settings_process PROPERTIES TIMEOUT 90)
foreach(language zh_CN zh_TW)
    add_test(NAME original_latex_input_settings_process_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/latex_input_settings_process.py" "$<TARGET_FILE:wxnotepad>"
        --language "${language}")
    set_tests_properties(original_latex_input_settings_process_${language} PROPERTIES TIMEOUT 90)
endforeach()
