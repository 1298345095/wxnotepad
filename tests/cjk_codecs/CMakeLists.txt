# A final subdirectory preserves existing parent and child test positions.
add_test(NAME original_mac_cjk_codecs COMMAND mac_cjk_codec)
set_tests_properties(original_mac_cjk_codecs PROPERTIES TIMEOUT 30)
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
add_test(NAME original_mac_cjk_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/mac_cjk_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-cjk-process")
set_tests_properties(original_mac_cjk_process PROPERTIES TIMEOUT 90)
add_test(NAME original_mac_cjk_current_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/mac_cjk_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --current
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/mac-cjk-current-process")
set_tests_properties(original_mac_cjk_current_process PROPERTIES TIMEOUT 90)

set_tests_properties(original_mac_cjk_codecs original_mac_cjk_encoding original_mac_cjk_native_keys
    original_mac_cjk_localized_2052 original_mac_cjk_localized_1028
    original_mac_cjk_process original_mac_cjk_current_process
    PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")

add_test(NAME original_korean_multibyte_codecs COMMAND korean_multibyte_codec)
set_tests_properties(original_korean_multibyte_codecs PROPERTIES TIMEOUT 30)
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
add_test(NAME original_korean_multibyte_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/korean_multibyte_encoding_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/korean-multibyte-process")
set_tests_properties(original_korean_multibyte_process PROPERTIES TIMEOUT 90)
add_test(NAME original_korean_multibyte_current_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/korean_multibyte_current_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/korean-multibyte-current_process")
set_tests_properties(original_korean_multibyte_current_process PROPERTIES TIMEOUT 90)
set_tests_properties(original_korean_multibyte_codecs original_korean_multibyte_encoding original_korean_multibyte_native_keys
    original_korean_multibyte_localized_2052 original_korean_multibyte_localized_1028
    original_korean_multibyte_process original_korean_multibyte_current_process
    PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")

add_test(NAME original_euc_jp_codec COMMAND euc_jp_codec)
set_tests_properties(original_euc_jp_codec PROPERTIES TIMEOUT 30)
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
    add_test(NAME original_euc_jp_${direction}_process COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/euc_jp_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${euc_jp_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/euc-jp-${direction}-process")
    set_tests_properties(original_euc_jp_${direction}_process PROPERTIES TIMEOUT 90)
endforeach()
set_tests_properties(original_euc_jp_codec original_euc_jp_encoding original_euc_jp_native_keys
    original_euc_jp_localized_2052 original_euc_jp_localized_1028
    original_euc_jp_source_process original_euc_jp_current_process
    PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")

add_test(NAME original_iso2022_kr_cn_codec COMMAND iso2022_kr_cn_codec)
set_tests_properties(original_iso2022_kr_cn_codec PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_iso2022_kr_cn_encoding COMMAND iso2022_kr_cn_encoding)
set_tests_properties(original_iso2022_kr_cn_encoding PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_iso2022_kr_cn_native_keys COMMAND iso2022_kr_cn_encoding)
set_tests_properties(original_iso2022_kr_cn_native_keys PROPERTIES TIMEOUT 90
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}" ENVIRONMENT "WXNOTEPAD_ISO2022_KR_CN_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_iso2022_kr_cn_localized_${language} COMMAND iso2022_kr_cn_encoding)
    set_tests_properties(original_iso2022_kr_cn_localized_${language} PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
        ENVIRONMENT "WXNOTEPAD_ISO2022_KR_CN_LANGUAGE=${language}")
endforeach()
foreach(direction source current)
    set(iso2022_direction)
    if(direction STREQUAL "current")
        set(iso2022_direction --current)
    endif()
    add_test(NAME original_iso2022_kr_cn_${direction}_process COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/iso2022_kr_cn_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" ${iso2022_direction}
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-kr-cn-${direction}-process")
    set_tests_properties(original_iso2022_kr_cn_${direction}_process PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME original_iso2022_kr_cn_raw_process COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/iso2022_kr_cn_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --raw
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-kr-cn-raw-process")
    set_tests_properties(original_iso2022_kr_cn_raw_process PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

add_test(NAME original_iso2022_jp_codec COMMAND iso2022_jp_codec)
set_tests_properties(original_iso2022_jp_codec PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_iso2022_jp_encoding COMMAND iso2022_jp_encoding)
set_tests_properties(original_iso2022_jp_encoding PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_iso2022_jp_native_keys COMMAND iso2022_jp_encoding)
set_tests_properties(original_iso2022_jp_native_keys PROPERTIES TIMEOUT 90
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}" ENVIRONMENT "WXNOTEPAD_ISO2022_JP_NATIVE_KEYS=1")
foreach(language 2052 1028)
    add_test(NAME original_iso2022_jp_localized_${language} COMMAND iso2022_jp_encoding)
    set_tests_properties(original_iso2022_jp_localized_${language} PROPERTIES TIMEOUT 90
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
        ENVIRONMENT "WXNOTEPAD_ISO2022_JP_NATIVE_KEYS=1;WXNOTEPAD_ISO2022_JP_LANGUAGE=${language}")
endforeach()
add_test(NAME original_iso2022_jp_source_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/iso2022_jp_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-jp-source-process")
set_tests_properties(original_iso2022_jp_source_process PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
add_test(NAME original_iso2022_jp_current_process COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/iso2022_jp_current_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}"
    --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-jp-current-process")
set_tests_properties(original_iso2022_jp_current_process PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
if(NOT WIN32)
    add_test(NAME original_iso2022_jp_raw_process COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/iso2022_jp_raw_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}"
        --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/iso2022-jp-raw-process")
    set_tests_properties(original_iso2022_jp_raw_process PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

foreach(order le be)
    foreach(transition new-window restart)
        set(handoff_case seven_bit_utf16_${order}_${transition}_process)
        add_test(NAME ${handoff_case} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/seven_bit_utf16_handoff_process.py" "$<TARGET_FILE:wxnotepad>"
            --cmake-dir "${CMAKE_BINARY_DIR}" --order ${order} --transition ${transition}
            --evidence "${CMAKE_BINARY_DIR}/Testing/Temporary/${handoff_case}")
        set_tests_properties(${handoff_case} PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    endforeach()
endforeach()
