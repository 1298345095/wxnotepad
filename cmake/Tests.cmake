function(add_editor_test target test_name timeout)
    set(source tests/${target}.cpp)
    if(ARGC GREATER 3)
        set(source "${ARGV3}")
    endif()
    add_gui_program(${target} "${source}" app_shell)
    add_test(NAME ${test_name} COMMAND ${target})
    set_tests_properties(${test_name} PROPERTIES TIMEOUT ${timeout})
endfunction()

# CTest order determines runner partitions and ordering within display sessions.
# Include these groups in order and append new tests at the end of the final group.
include("${CMAKE_CURRENT_LIST_DIR}/tests/Process.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tests/Application.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tests/Editor.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tests/SyntaxAndSearch.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tests/NativeRegressions.cmake")
