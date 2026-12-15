add_test(NAME packaged_startup_search COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_search PROPERTIES TIMEOUT 120)

foreach(scenario forms forward session)
    add_test(NAME packaged_startup_search_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario})
    set_tests_properties(packaged_startup_search_${scenario} PROPERTIES TIMEOUT 120)
endforeach()

foreach(language en zh_CN zh_TW)
    add_test(NAME packaged_startup_search_lifecycle_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario lifecycle --language ${language})
    set_tests_properties(packaged_startup_search_lifecycle_${language} PROPERTIES TIMEOUT 120)
endforeach()
add_test(NAME packaged_startup_search_multifile COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario multifile)
set_tests_properties(packaged_startup_search_multifile PROPERTIES TIMEOUT 120)

foreach(language en zh_CN zh_TW)
    add_test(NAME packaged_startup_search_feedback_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario feedback --language ${language})
    set_tests_properties(packaged_startup_search_feedback_${language} PROPERTIES TIMEOUT 120)
endforeach()

add_test(NAME packaged_startup_search_preferences COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario preferences)
set_tests_properties(packaged_startup_search_preferences PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_title_scheme COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_title_scheme_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_title_scheme PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_title_scheme_routing COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_title_scheme_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario routing)
set_tests_properties(packaged_startup_title_scheme_routing PROPERTIES TIMEOUT 120)

add_test(NAME packaged_startup_title_scheme_parsing COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_title_scheme_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario parsing)
set_tests_properties(packaged_startup_title_scheme_parsing PROPERTIES TIMEOUT 120)

foreach(scenario lifecycle dispatch)
    add_test(NAME packaged_startup_title_scheme_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_title_scheme_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario})
    set_tests_properties(packaged_startup_title_scheme_${scenario} PROPERTIES TIMEOUT 120)
endforeach()

add_test(NAME packaged_startup_current_format COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}")
set_tests_properties(packaged_startup_current_format PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_format_aliases COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario aliases)
set_tests_properties(packaged_startup_format_aliases PROPERTIES TIMEOUT 120)
foreach(language IN ITEMS en zh_CN zh_TW)
    add_test(NAME packaged_startup_format_routing_${language} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_routes.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --language ${language})
    set_tests_properties(packaged_startup_format_routing_${language} PROPERTIES TIMEOUT 120)
endforeach()
add_test(NAME packaged_startup_format_multifile COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_routes.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario multifile)
set_tests_properties(packaged_startup_format_multifile PROPERTIES TIMEOUT 120)
add_test(NAME packaged_startup_format_saves COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_routes.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario saves)
set_tests_properties(packaged_startup_format_saves PROPERTIES TIMEOUT 120)
foreach(scenario IN ITEMS ansi empty eol help)
    add_test(NAME packaged_startup_format_${scenario} COMMAND "${Python3_EXECUTABLE}" -X utf8
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_format_process.py" "$<TARGET_FILE:wxnotepad>"
        --cmake-dir "${CMAKE_BINARY_DIR}" --scenario ${scenario})
    set_tests_properties(packaged_startup_format_${scenario} PROPERTIES TIMEOUT 120)
endforeach()

add_test(NAME packaged_startup_search_combined COMMAND "${Python3_EXECUTABLE}" -X utf8
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_search_process.py" "$<TARGET_FILE:wxnotepad>"
    --cmake-dir "${CMAKE_BINARY_DIR}" --scenario combined)
set_tests_properties(packaged_startup_search_combined PROPERTIES TIMEOUT 120)
