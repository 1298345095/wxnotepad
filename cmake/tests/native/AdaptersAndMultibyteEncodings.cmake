if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(core_port_adapters tests/core_port_adapters.cpp)
    target_include_directories(core_port_adapters PRIVATE src)
    target_link_libraries(core_port_adapters PRIVATE wx::base Threads::Threads)
    target_link_options(core_port_adapters PRIVATE -Wl,--wrap=_ZNSt6chrono3_V212steady_clock3nowEv)
    add_subdirectory(tests/core_adapters)
endif()

add_executable(mac_cjk_codec tests/mac_cjk_codec.cpp)
target_link_libraries(mac_cjk_codec PRIVATE editor_features)
target_compile_definitions(mac_cjk_codec PRIVATE
    "MAC_CJK_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_320\"")
if(MSVC)
    target_compile_options(mac_cjk_codec PRIVATE /utf-8)
endif()
add_gui_program(mac_cjk_encoding tests/single_byte_encoding.cpp app_shell)
target_compile_definitions(mac_cjk_encoding PRIVATE MAC_CJK_CODECS
    "SINGLE_BYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_320\"")
add_dependencies(mac_cjk_encoding wxnotepad_catalogs)

add_executable(korean_multibyte_codec tests/korean_multibyte_codec.cpp)
target_link_libraries(korean_multibyte_codec PRIVATE editor_features)
target_compile_definitions(korean_multibyte_codec PRIVATE
    "KOREAN_MULTIBYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_319\"")
if(MSVC)
    target_compile_options(korean_multibyte_codec PRIVATE /utf-8)
endif()
add_gui_program(korean_multibyte_encoding tests/korean_multibyte_encoding.cpp app_shell)
target_compile_definitions(korean_multibyte_encoding PRIVATE
    "KOREAN_MULTIBYTE_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_319\"")
add_dependencies(korean_multibyte_encoding wxnotepad_catalogs)

add_executable(euc_jp_codec tests/euc_jp_codec.cpp)
target_link_libraries(euc_jp_codec PRIVATE editor_features)
target_compile_definitions(euc_jp_codec PRIVATE
    "EUC_JP_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_318\"")
if(MSVC)
    target_compile_options(euc_jp_codec PRIVATE /utf-8)
endif()
add_gui_program(euc_jp_encoding tests/euc_jp_encoding.cpp app_shell)
target_compile_definitions(euc_jp_encoding PRIVATE
    "EUC_JP_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_318\"")
add_dependencies(euc_jp_encoding wxnotepad_catalogs)

add_executable(iso2022_jp_codec tests/iso2022_jp_codec.cpp)
target_link_libraries(iso2022_jp_codec PRIVATE editor_features)
target_compile_definitions(iso2022_jp_codec PRIVATE
    ISO2022_JP_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/encoding_324")
if(MSVC)
    target_compile_options(iso2022_jp_codec PRIVATE /utf-8)
endif()
add_gui_program(iso2022_jp_encoding tests/iso2022_jp_encoding.cpp app_shell)
target_compile_definitions(iso2022_jp_encoding PRIVATE
    ISO2022_JP_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures/encoding_324")
add_dependencies(iso2022_jp_encoding wxnotepad_catalogs)

# Register new CJK cases after the existing fuzz and core-adapter child directories.
add_subdirectory(tests/cjk_codecs)

if(WIN32)
    add_gui_program(hangul_transliteration tests/hangul_transliteration.cpp app_shell)
    target_compile_definitions(hangul_transliteration PRIVATE
        "HANGUL_STATE_REFERENCE=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/hangul_reference.tsv\"")
    add_subdirectory(tests/hangul_transliteration)
    add_gui_program(latin_transliteration tests/latin_transliteration.cpp app_shell)
    target_compile_definitions(latin_transliteration PRIVATE
        "LATIN_REFERENCE=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/latin_reference.tsv\""
        "LATIN_FILES=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/latin_files_reference.tsv\"")
    add_dependencies(latin_transliteration wxnotepad_catalogs)
    add_subdirectory(tests/latin_transliteration)
endif()

add_gui_program(file_properties_links tests/file_properties_links.cpp app_shell)
add_dependencies(file_properties_links wxnotepad_catalogs)
add_subdirectory(tests/file_properties_links)

add_executable(iso2022_kr_cn_codec tests/iso2022_kr_cn_codec.cpp)
target_link_libraries(iso2022_kr_cn_codec PRIVATE editor_features)
target_compile_definitions(iso2022_kr_cn_codec PRIVATE
    "ISO2022_KR_CN_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_325\"")
if(MSVC)
    target_compile_options(iso2022_kr_cn_codec PRIVATE /utf-8)
endif()
add_gui_program(iso2022_kr_cn_encoding tests/iso2022_kr_cn_encoding.cpp app_shell)
target_compile_definitions(iso2022_kr_cn_encoding PRIVATE
    "ISO2022_KR_CN_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_325\"")
add_dependencies(iso2022_kr_cn_encoding wxnotepad_catalogs)

add_executable(chinese_cns_codec tests/chinese_cns_codec.cpp)
target_link_libraries(chinese_cns_codec PRIVATE editor_features)
target_compile_definitions(chinese_cns_codec PRIVATE
    "CHINESE_CNS_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_321\"")
if(MSVC)
    target_compile_options(chinese_cns_codec PRIVATE /utf-8)
endif()
add_test(NAME original_chinese_cns_codec COMMAND chinese_cns_codec)
set_tests_properties(original_chinese_cns_codec PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")

add_gui_program(chinese_cns_encoding tests/chinese_cns_encoding.cpp app_shell)
target_compile_definitions(chinese_cns_encoding PRIVATE
    "CHINESE_CNS_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_321\"")
add_dependencies(chinese_cns_encoding wxnotepad_catalogs)
add_test(NAME original_chinese_cns_encoding COMMAND chinese_cns_encoding)
set_tests_properties(original_chinese_cns_encoding PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_chinese_cns_native_keys COMMAND chinese_cns_encoding)
set_tests_properties(original_chinese_cns_native_keys PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    ENVIRONMENT "WXNOTEPAD_CHINESE_CNS_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_chinese_cns_localized_${language} COMMAND chinese_cns_encoding)
    set_tests_properties(original_chinese_cns_localized_${language} PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
        ENVIRONMENT "WXNOTEPAD_CHINESE_CNS_NATIVE_KEYS=1;WXNOTEPAD_CHINESE_CNS_LANGUAGE=${language}")
endforeach()
foreach(direction source current)
    set(chinese_cns_direction)
    if(direction STREQUAL "current")
        set(chinese_cns_direction --current)
    endif()
    add_test(NAME original_chinese_cns_${direction}_process COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/chinese_cns_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${chinese_cns_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/chinese-cns-${direction}-process")
    set_tests_properties(original_chinese_cns_${direction}_process PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()
add_executable(utf7_hz_codec tests/utf7_hz_codec.cpp)
target_link_libraries(utf7_hz_codec PRIVATE editor_features)
target_compile_definitions(utf7_hz_codec PRIVATE
    "UTF7_HZ_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_323\"")
if(MSVC)
    target_compile_options(utf7_hz_codec PRIVATE /utf-8)
endif()
add_gui_program(utf7_hz_encoding tests/utf7_hz_encoding.cpp app_shell)
target_compile_definitions(utf7_hz_encoding PRIVATE
    "UTF7_HZ_FIXTURES=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoding_323\"")
add_dependencies(utf7_hz_encoding wxnotepad_catalogs)
add_subdirectory(tests/utf7_hz)
