# Append after the existing child registrations to retain every previous CTest position.
add_test(NAME original_file_properties_links COMMAND file_properties_links)
set_tests_properties(original_file_properties_links PROPERTIES TIMEOUT 60
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
