if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(core_port_adapters tests/core_port_adapters.cpp)
    target_include_directories(core_port_adapters PRIVATE src)
    target_link_libraries(core_port_adapters PRIVATE wx::base Threads::Threads)
    target_link_options(core_port_adapters PRIVATE -Wl,--wrap=_ZNSt6chrono3_V212steady_clock3nowEv)
    add_test(NAME native_core_port_adapters COMMAND core_port_adapters)
    set_tests_properties(native_core_port_adapters PROPERTIES TIMEOUT 20)
endif()

add_executable(mac_cjk_codec tests/mac_cjk_codec.cpp)
target_link_libraries(mac_cjk_codec PRIVATE editor_features)
target_compile_definitions(mac_cjk_codec PRIVATE
    "MAC_CJK_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_320\"")
if(MSVC)
    target_compile_options(mac_cjk_codec PRIVATE /utf-8)
endif()
add_test(NAME original_mac_cjk_codecs COMMAND mac_cjk_codec)
set_tests_properties(original_mac_cjk_codecs PROPERTIES TIMEOUT 30)

add_gui_program(mac_cjk_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(mac_cjk_encoding PRIVATE MAC_CJK_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_320\"")
add_dependencies(mac_cjk_encoding wxnotepad_catalogs)
add_test(NAME original_mac_cjk_encoding COMMAND mac_cjk_encoding)
set_tests_properties(original_mac_cjk_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_mac_cjk_native_keys COMMAND mac_cjk_encoding)
set_tests_properties(original_mac_cjk_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_mac_cjk_localized_${language} COMMAND mac_cjk_encoding)
    set_tests_properties(original_mac_cjk_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS=1;WXNOTEPAD_SINGLE_BYTE_LANGUAGE=${language}")
endforeach()
add_test(NAME original_mac_cjk_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/mac_cjk_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-cjk-process")
set_tests_properties(original_mac_cjk_process PROPERTIES TIMEOUT 90)
add_test(NAME original_mac_cjk_current_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/mac_cjk_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --current
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-cjk-current-process")
set_tests_properties(original_mac_cjk_current_process PROPERTIES TIMEOUT 90)

add_executable(korean_multibyte_codec tests/korean_multibyte_codec.cpp)
target_link_libraries(korean_multibyte_codec PRIVATE editor_features)
target_compile_definitions(korean_multibyte_codec PRIVATE
    "KOREAN_MULTIBYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_319\"")
if(MSVC)
    target_compile_options(korean_multibyte_codec PRIVATE /utf-8)
endif()
add_test(NAME original_korean_multibyte_codecs COMMAND korean_multibyte_codec)
set_tests_properties(original_korean_multibyte_codecs PROPERTIES TIMEOUT 30)

add_gui_program(korean_multibyte_encoding tests/korean_multibyte_encoding.cpp app_shell)
target_compile_definitions(korean_multibyte_encoding PRIVATE
    "KOREAN_MULTIBYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_319\"")
add_dependencies(korean_multibyte_encoding wxnotepad_catalogs)
add_test(NAME original_korean_multibyte_encoding COMMAND korean_multibyte_encoding)
set_tests_properties(original_korean_multibyte_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_korean_multibyte_native_keys COMMAND korean_multibyte_encoding)
set_tests_properties(original_korean_multibyte_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_KOREAN_MULTIBYTE_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_korean_multibyte_localized_${language} COMMAND korean_multibyte_encoding)
    set_tests_properties(original_korean_multibyte_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_KOREAN_MULTIBYTE_NATIVE_KEYS=1;WXNOTEPAD_KOREAN_MULTIBYTE_LANGUAGE=${language}")
endforeach()
add_test(NAME original_korean_multibyte_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/korean_multibyte_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/korean-multibyte-process")
set_tests_properties(original_korean_multibyte_process PROPERTIES TIMEOUT 90)
add_test(NAME original_korean_multibyte_current_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/korean_multibyte_current_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/korean-multibyte-current_process")
set_tests_properties(original_korean_multibyte_current_process PROPERTIES TIMEOUT 90)

add_executable(euc_jp_codec tests/euc_jp_codec.cpp)
target_link_libraries(euc_jp_codec PRIVATE editor_features)
target_compile_definitions(euc_jp_codec PRIVATE
    "EUC_JP_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_318\"")
if(MSVC)
    target_compile_options(euc_jp_codec PRIVATE /utf-8)
endif()
add_test(NAME original_euc_jp_codec COMMAND euc_jp_codec)
set_tests_properties(original_euc_jp_codec PROPERTIES TIMEOUT 30)

add_gui_program(euc_jp_encoding tests/euc_jp_encoding.cpp app_shell)
target_compile_definitions(euc_jp_encoding PRIVATE
    "EUC_JP_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_318\"")
add_dependencies(euc_jp_encoding wxnotepad_catalogs)
add_test(NAME original_euc_jp_encoding COMMAND euc_jp_encoding)
set_tests_properties(original_euc_jp_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_euc_jp_native_keys COMMAND euc_jp_encoding)
set_tests_properties(original_euc_jp_native_keys PROPERTIES TIMEOUT 90 ENVIRONMENT "WXNOTEPAD_EUC_JP_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_euc_jp_localized_${language} COMMAND euc_jp_encoding)
    set_tests_properties(original_euc_jp_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_EUC_JP_NATIVE_KEYS=1;WXNOTEPAD_EUC_JP_LANGUAGE=${language}")
endforeach()
foreach(direction source current)
    set(euc_jp_direction)
    if(direction STREQUAL "current")
        set(euc_jp_direction --current)
    endif()
    add_test(NAME original_euc_jp_${direction}_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/euc_jp_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${euc_jp_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/euc-jp-${direction}-process")
    set_tests_properties(original_euc_jp_${direction}_process PROPERTIES TIMEOUT 90)
endforeach()

add_executable(iso2022_jp_codec tests/iso2022_jp_codec.cpp)
target_link_libraries(iso2022_jp_codec PRIVATE editor_features)
target_compile_definitions(iso2022_jp_codec PRIVATE
    ISO2022_JP_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_324")
if(MSVC)
    target_compile_options(iso2022_jp_codec PRIVATE /utf-8)
endif()
add_test(NAME original_iso2022_jp_codec COMMAND iso2022_jp_codec)
set_tests_properties(original_iso2022_jp_codec PROPERTIES TIMEOUT 30)

add_gui_program(iso2022_jp_encoding tests/iso2022_jp_encoding.cpp app_shell)
target_compile_definitions(iso2022_jp_encoding PRIVATE
    ISO2022_JP_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_324")
add_dependencies(iso2022_jp_encoding wxnotepad_catalogs)
add_test(NAME original_iso2022_jp_encoding COMMAND iso2022_jp_encoding)
set_tests_properties(original_iso2022_jp_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_iso2022_jp_native_keys COMMAND iso2022_jp_encoding)
set_tests_properties(original_iso2022_jp_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_ISO2022_JP_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_iso2022_jp_localized_${language} COMMAND iso2022_jp_encoding)
    set_tests_properties(original_iso2022_jp_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_ISO2022_JP_NATIVE_KEYS=1;WXNOTEPAD_ISO2022_JP_LANGUAGE=${language}")
endforeach()
add_test(NAME original_iso2022_jp_source_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso2022_jp_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-jp-source-process")
set_tests_properties(original_iso2022_jp_source_process PROPERTIES TIMEOUT 90)
add_test(NAME original_iso2022_jp_current_process COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso2022_jp_current_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-jp-current-process")
set_tests_properties(original_iso2022_jp_current_process PROPERTIES TIMEOUT 90)
if(NOT WIN32)
    add_test(NAME original_iso2022_jp_raw_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso2022_jp_raw_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-jp-raw-process")
    set_tests_properties(original_iso2022_jp_raw_process PROPERTIES TIMEOUT 90)
endif()

foreach(order le be)
    foreach(transition new-window restart)
        set(handoff_case seven_bit_utf16_${order}_${transition}_process)
        add_test(NAME ${handoff_case} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/seven_bit_utf16_handoff_process.py" "$<TARGET_FILE:wxnotepad>"
            --cmake-dir "${CMAKE_BINARY_DIR}" --order ${order} --transition ${transition}
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/${handoff_case}")
        set_tests_properties(${handoff_case} PROPERTIES TIMEOUT 90)
    endforeach()
endforeach()

if(WIN32)
    add_gui_program(hangul_transliteration tests/hangul_transliteration.cpp app_shell)
    target_compile_definitions(hangul_transliteration PRIVATE
        "HANGUL_STATE_REFERENCE=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/hangul_reference.tsv\"")
    add_test(NAME original_hangul_transliteration COMMAND hangul_transliteration)
    set_tests_properties(original_hangul_transliteration PROPERTIES TIMEOUT 90)
    add_test(NAME original_hangul_transliteration_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/hangul_transliteration_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/hangul-process")
    set_tests_properties(original_hangul_transliteration_process PROPERTIES TIMEOUT 90)

    add_gui_program(latin_transliteration tests/latin_transliteration.cpp app_shell)
    target_compile_definitions(latin_transliteration PRIVATE
        "LATIN_REFERENCE=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/latin_reference.tsv\""
        "LATIN_FILES=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/data/latin_files_reference.tsv\"")
    add_dependencies(latin_transliteration wxnotepad_catalogs)
    add_test(NAME original_latin_transliteration COMMAND latin_transliteration)
    set_tests_properties(original_latin_transliteration PROPERTIES TIMEOUT 90)
    foreach(language 2052 1028)
        add_test(NAME original_latin_transliteration_localized_${language} COMMAND latin_transliteration)
        set_tests_properties(original_latin_transliteration_localized_${language} PROPERTIES TIMEOUT 90
            ENVIRONMENT "WXNOTEPAD_LATIN_LANGUAGE=${language}")
    endforeach()
endif()

add_gui_program(file_properties_links tests/file_properties_links.cpp app_shell)
add_dependencies(file_properties_links wxnotepad_catalogs)
add_test(NAME original_file_properties_links COMMAND file_properties_links)
set_tests_properties(original_file_properties_links PROPERTIES TIMEOUT 60)
if(UNIX AND NOT APPLE)
    add_test(NAME original_file_properties_links_native COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/file_properties_links_native.py" "$<TARGET_FILE:file_properties_links>")
    set_tests_properties(original_file_properties_links_native PROPERTIES TIMEOUT 90)
    add_test(NAME original_file_properties_links_manager COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/file_properties_links_native.py" "$<TARGET_FILE:file_properties_links>"
        --properties)
    set_tests_properties(original_file_properties_links_manager PROPERTIES TIMEOUT 90)
    foreach(language 2052 1028)
        add_test(NAME original_file_properties_links_localized_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/file_properties_links_native.py" "$<TARGET_FILE:file_properties_links>")
        set_tests_properties(original_file_properties_links_localized_${language} PROPERTIES TIMEOUT 90
            ENVIRONMENT "WXNOTEPAD_FILE_ACTION_LANGUAGE=${language}")
    endforeach()
endif()

add_executable(iso2022_kr_cn_codec tests/iso2022_kr_cn_codec.cpp)
target_link_libraries(iso2022_kr_cn_codec PRIVATE editor_features)
target_compile_definitions(iso2022_kr_cn_codec PRIVATE
    "ISO2022_KR_CN_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_325\"")
if(MSVC)
    target_compile_options(iso2022_kr_cn_codec PRIVATE /utf-8)
endif()
add_test(NAME original_iso2022_kr_cn_codec COMMAND iso2022_kr_cn_codec)
set_tests_properties(original_iso2022_kr_cn_codec PROPERTIES TIMEOUT 30)

add_gui_program(iso2022_kr_cn_encoding tests/iso2022_kr_cn_encoding.cpp app_shell)
target_compile_definitions(iso2022_kr_cn_encoding PRIVATE
    "ISO2022_KR_CN_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_325\"")
add_dependencies(iso2022_kr_cn_encoding wxnotepad_catalogs)
add_test(NAME original_iso2022_kr_cn_encoding COMMAND iso2022_kr_cn_encoding)
set_tests_properties(original_iso2022_kr_cn_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_iso2022_kr_cn_native_keys COMMAND iso2022_kr_cn_encoding)
set_tests_properties(original_iso2022_kr_cn_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_ISO2022_KR_CN_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_iso2022_kr_cn_localized_${language} COMMAND iso2022_kr_cn_encoding)
    set_tests_properties(original_iso2022_kr_cn_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_ISO2022_KR_CN_LANGUAGE=${language}")
endforeach()
foreach(direction source current)
    set(iso2022_direction)
    if(direction STREQUAL "current")
        set(iso2022_direction --current)
    endif()
    add_test(NAME original_iso2022_kr_cn_${direction}_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso2022_kr_cn_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${iso2022_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-kr-cn-${direction}-process")
    set_tests_properties(original_iso2022_kr_cn_${direction}_process PROPERTIES TIMEOUT 90)
endforeach()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME original_iso2022_kr_cn_raw_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/iso2022_kr_cn_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --raw
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-kr-cn-raw-process")
    set_tests_properties(original_iso2022_kr_cn_raw_process PROPERTIES TIMEOUT 90)
endif()

add_executable(chinese_cns_codec tests/chinese_cns_codec.cpp)
target_link_libraries(chinese_cns_codec PRIVATE editor_features)
target_compile_definitions(chinese_cns_codec PRIVATE
    "CHINESE_CNS_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_321\"")
if(MSVC)
    target_compile_options(chinese_cns_codec PRIVATE /utf-8)
endif()
add_test(NAME original_chinese_cns_codec COMMAND chinese_cns_codec)
set_tests_properties(original_chinese_cns_codec PROPERTIES TIMEOUT 30)

add_gui_program(chinese_cns_encoding tests/chinese_cns_encoding.cpp app_shell)
target_compile_definitions(chinese_cns_encoding PRIVATE
    "CHINESE_CNS_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_321\"")
add_dependencies(chinese_cns_encoding wxnotepad_catalogs)
add_test(NAME original_chinese_cns_encoding COMMAND chinese_cns_encoding)
set_tests_properties(original_chinese_cns_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_chinese_cns_native_keys COMMAND chinese_cns_encoding)
set_tests_properties(original_chinese_cns_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_CHINESE_CNS_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_chinese_cns_localized_${language} COMMAND chinese_cns_encoding)
    set_tests_properties(original_chinese_cns_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_CHINESE_CNS_NATIVE_KEYS=1;WXNOTEPAD_CHINESE_CNS_LANGUAGE=${language}")
endforeach()
foreach(direction source current)
    set(chinese_cns_direction)
    if(direction STREQUAL "current")
        set(chinese_cns_direction --current)
    endif()
    add_test(NAME original_chinese_cns_${direction}_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/chinese_cns_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${chinese_cns_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/chinese-cns-${direction}-process")
    set_tests_properties(original_chinese_cns_${direction}_process PROPERTIES TIMEOUT 90)
endforeach()

add_executable(utf7_hz_codec tests/utf7_hz_codec.cpp)
target_link_libraries(utf7_hz_codec PRIVATE editor_features)
target_compile_definitions(utf7_hz_codec PRIVATE
    "UTF7_HZ_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_323\"")
if(MSVC)
    target_compile_options(utf7_hz_codec PRIVATE /utf-8)
endif()
add_test(NAME original_utf7_hz_codec COMMAND utf7_hz_codec)
set_tests_properties(original_utf7_hz_codec PROPERTIES TIMEOUT 30)

add_gui_program(utf7_hz_encoding tests/utf7_hz_encoding.cpp app_shell)
target_compile_definitions(utf7_hz_encoding PRIVATE
    "UTF7_HZ_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_323\"")
add_dependencies(utf7_hz_encoding wxnotepad_catalogs)
add_test(NAME original_utf7_hz_encoding COMMAND utf7_hz_encoding)
set_tests_properties(original_utf7_hz_encoding PROPERTIES TIMEOUT 90)
add_test(NAME original_utf7_hz_native_keys COMMAND utf7_hz_encoding)
set_tests_properties(original_utf7_hz_native_keys PROPERTIES TIMEOUT 90
    ENVIRONMENT "WXNOTEPAD_UTF7_HZ_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_utf7_hz_localized_${language} COMMAND utf7_hz_encoding)
    set_tests_properties(original_utf7_hz_localized_${language} PROPERTIES TIMEOUT 90
        ENVIRONMENT "WXNOTEPAD_UTF7_HZ_LANGUAGE=${language}")
endforeach()
foreach(direction source current)
    set(utf7_hz_direction)
    if(direction STREQUAL current)
        set(utf7_hz_direction --current)
    endif()
    add_test(NAME original_utf7_hz_${direction}_process COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/utf7_hz_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${utf7_hz_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/utf7-hz-${direction}-process")
    set_tests_properties(original_utf7_hz_${direction}_process PROPERTIES TIMEOUT 90)
endforeach()
