# Measure maintained targets, including inline adapters exercised by tests.
# The frozen upstream core, imported deps and ordinary builds keep their normal flags.
if(WXNOTEPAD_ENABLE_COVERAGE)
    get_property(coverage_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS coverage_targets)
        if(target STREQUAL "notepad4_core")
            continue()
        endif()
        get_target_property(target_type ${target} TYPE)
        if(target_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|OBJECT_LIBRARY)$")
            target_compile_options(${target} PRIVATE
                --coverage -O0 -g1 -fprofile-abs-path -fprofile-update=atomic)
            if(target_type STREQUAL "EXECUTABLE")
                target_link_options(${target} PRIVATE --coverage)
            endif()
        endif()
    endforeach()
endif()
