# Append after the existing child registrations to retain every previous CTest position.
add_test(NAME original_file_properties_links COMMAND file_properties_links)
set_tests_properties(original_file_properties_links PROPERTIES TIMEOUT 60
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")

if(UNIX AND NOT APPLE)
    add_test(NAME original_file_properties_links_native COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/file_properties_links_native.py" "$<TARGET_FILE:file_properties_links>")
    set_tests_properties(original_file_properties_links_native PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    add_test(NAME original_file_properties_links_manager COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/file_properties_links_native.py" "$<TARGET_FILE:file_properties_links>" --properties)
    set_tests_properties(original_file_properties_links_manager PROPERTIES TIMEOUT 90 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

if(UNIX AND NOT APPLE)
    foreach(language 2052 1028)
        add_test(NAME original_file_properties_links_localized_${language} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tests/file_properties_links_native.py" "$<TARGET_FILE:file_properties_links>")
        set_tests_properties(original_file_properties_links_localized_${language} PROPERTIES TIMEOUT 90
            ENVIRONMENT "WXNOTEPAD_FILE_ACTION_LANGUAGE=${language}" WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    endforeach()
endif()
