# Remaining Windows pages reuse the established public file/encoding seams in
# their own registered cases, retaining the existing cases and their deadlines.
add_gui_program(remaining_windows_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(remaining_windows_encoding PRIVATE REMAINING_WINDOWS_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_314\"")
add_dependencies(remaining_windows_encoding wxnotepad_catalogs)
add_test(NAME original_remaining_windows_encoding COMMAND remaining_windows_encoding)
set_tests_properties(original_remaining_windows_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_remaining_windows_native_keys COMMAND remaining_windows_encoding)
set_tests_properties(original_remaining_windows_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_remaining_windows_localized_${language} COMMAND remaining_windows_encoding)
    set_tests_properties(original_remaining_windows_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()
add_test(NAME original_remaining_windows_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/remaining_windows_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/remaining-windows-process")
set_tests_properties(original_remaining_windows_process PROPERTIES TIMEOUT 90)
add_test(NAME original_remaining_windows_current_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/remaining_windows_current_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/remaining-windows-current-process")
set_tests_properties(original_remaining_windows_current_process PROPERTIES TIMEOUT 90)

# ISO/KOI8 reuse the approved original file-flow seams.
add_gui_program(iso_koi8_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(iso_koi8_encoding PRIVATE ISO_KOI8_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_315\"")
add_dependencies(iso_koi8_encoding wxnotepad_catalogs)
add_test(NAME original_iso_koi8_encoding COMMAND iso_koi8_encoding)
set_tests_properties(original_iso_koi8_encoding PROPERTIES TIMEOUT 90)

add_test(NAME original_iso_koi8_native_keys COMMAND iso_koi8_encoding)
set_tests_properties(original_iso_koi8_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_iso_koi8_localized_${language} COMMAND iso_koi8_encoding)
    set_tests_properties(original_iso_koi8_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()
# Four pages per packaged scene retain the existing 90-second process budget.
foreach(group RANGE 0 3)
    add_test(NAME original_iso_koi8_process_${group} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso_koi8_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group ${group}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso-koi8-process-${group}")
    set_tests_properties(original_iso_koi8_process_${group} PROPERTIES TIMEOUT 90)
    add_test(NAME original_iso_koi8_current_process_${group} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso_koi8_current_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group ${group}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso-koi8-current-process-${group}")
    set_tests_properties(original_iso_koi8_current_process_${group} PROPERTIES TIMEOUT 90)
endforeach()
add_executable(iso_koi8_codec tests/iso_koi8_codec.cpp)
target_link_libraries(iso_koi8_codec PRIVATE editor_features)
target_compile_definitions(iso_koi8_codec PRIVATE
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_315\"")
if(MSVC)
    target_compile_options(iso_koi8_codec PRIVATE /utf-8)
endif()
add_test(NAME original_iso_koi8_codec COMMAND iso_koi8_codec)
set_tests_properties(original_iso_koi8_codec PROPERTIES TIMEOUT 30)

add_executable(oem_dos_codec tests/oem_dos_codec.cpp)
target_link_libraries(oem_dos_codec PRIVATE editor_features)
target_compile_definitions(oem_dos_codec PRIVATE
    "OEM_DOS_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_316\"")
if(MSVC)
    target_compile_options(oem_dos_codec PRIVATE /utf-8)
endif()
add_test(NAME original_oem_dos_codecs COMMAND oem_dos_codec)
set_tests_properties(original_oem_dos_codecs PROPERTIES TIMEOUT 30)

add_gui_program(oem_dos_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(oem_dos_encoding PRIVATE OEM_DOS_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_316\"")
add_dependencies(oem_dos_encoding wxnotepad_catalogs)
add_test(NAME original_oem_dos_encoding COMMAND oem_dos_encoding)
set_tests_properties(original_oem_dos_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_oem_dos_native_keys COMMAND oem_dos_encoding)
set_tests_properties(original_oem_dos_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_oem_dos_localized_${language} COMMAND oem_dos_encoding)
    set_tests_properties(original_oem_dos_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()

# Four pages per process case retain the original 90-second lifecycle guard.
foreach(group RANGE 0 3)
    add_test(NAME original_oem_dos_process_${group} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/oem_dos_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/oem-dos-process-${group}")
    set_tests_properties(original_oem_dos_process_${group} PROPERTIES TIMEOUT 90)
    add_test(NAME original_oem_dos_current_process_${group} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/oem_dos_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}" --current
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/oem-dos-current-process-${group}")
    set_tests_properties(original_oem_dos_current_process_${group} PROPERTIES TIMEOUT 90)
endforeach()

add_executable(mac_single_byte_codec tests/mac_single_byte_codec.cpp)
target_link_libraries(mac_single_byte_codec PRIVATE editor_features)
target_compile_definitions(mac_single_byte_codec PRIVATE
    "MAC_SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_317\"")
if(MSVC)
    target_compile_options(mac_single_byte_codec PRIVATE /utf-8)
endif()
add_test(NAME original_mac_single_byte_codecs COMMAND mac_single_byte_codec)
set_tests_properties(original_mac_single_byte_codecs PROPERTIES TIMEOUT 30)

# Macintosh single-byte pages retain the existing public file/menu seams.
add_gui_program(mac_single_byte_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(mac_single_byte_encoding PRIVATE MAC_SINGLE_BYTE_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_317\"")
add_dependencies(mac_single_byte_encoding wxnotepad_catalogs)
add_test(NAME original_mac_single_byte_encoding COMMAND mac_single_byte_encoding)
set_tests_properties(original_mac_single_byte_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_mac_single_byte_native_keys COMMAND mac_single_byte_encoding)
set_tests_properties(original_mac_single_byte_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_mac_single_byte_localized_${language} COMMAND mac_single_byte_encoding)
    set_tests_properties(original_mac_single_byte_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()

# Four pages per process case retain the existing 90-second lifecycle guard.
foreach(group RANGE 0 2)
    add_test(NAME original_mac_single_byte_process_${group} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/mac_single_byte_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-single-byte-process-${group}")
    set_tests_properties(original_mac_single_byte_process_${group} PROPERTIES TIMEOUT 90)
    add_test(NAME original_mac_single_byte_current_process_${group} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/mac_single_byte_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}" --current
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-single-byte-current-process-${group}")
    set_tests_properties(original_mac_single_byte_current_process_${group} PROPERTIES TIMEOUT 90)
endforeach()

add_executable(ebcdic_codec tests/ebcdic_codec.cpp)
target_link_libraries(ebcdic_codec PRIVATE editor_features)
target_compile_definitions(ebcdic_codec PRIVATE
    "EBCDIC_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_322\"")
if(MSVC)
    target_compile_options(ebcdic_codec PRIVATE /utf-8)
endif()
add_test(NAME original_ebcdic_codecs COMMAND ebcdic_codec)
set_tests_properties(original_ebcdic_codecs PROPERTIES TIMEOUT 30)

add_gui_program(ebcdic_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(ebcdic_encoding PRIVATE EBCDIC_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_322\"")
add_dependencies(ebcdic_encoding wxnotepad_catalogs)
add_test(NAME original_ebcdic_encoding COMMAND ebcdic_encoding)
set_tests_properties(original_ebcdic_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_ebcdic_native_keys COMMAND ebcdic_encoding)
set_tests_properties(original_ebcdic_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_ebcdic_localized_${language} COMMAND ebcdic_encoding)
    set_tests_properties(original_ebcdic_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()

# Three EBCDIC pages per process case retain the original 90-second lifecycle guard.
foreach(group RANGE 0 1)
    add_test(NAME original_ebcdic_process_${group} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ebcdic_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/ebcdic-process-${group}")
    set_tests_properties(original_ebcdic_process_${group} PROPERTIES TIMEOUT 90)
    add_test(NAME original_ebcdic_current_process_${group} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ebcdic_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --group "${group}" --current
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/ebcdic-current-process-${group}")
    set_tests_properties(original_ebcdic_current_process_${group} PROPERTIES TIMEOUT 90)
endforeach()
