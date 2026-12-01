# A final subdirectory keeps existing parent and fuzz-corpus test indices stable.
add_test(NAME native_core_port_adapters COMMAND core_port_adapters)
set_tests_properties(native_core_port_adapters PROPERTIES TIMEOUT 20)
