# Each test file is its own standalone executable (each has its own main()
# via the minimal Unity-style harness), registered individually with CTest
# so a failure in one translation unit is reported distinctly.

set(UNITY_SOURCES ${CMAKE_SOURCE_DIR}/third_party/unity/unity.c)
set(UNITY_INCLUDE ${CMAKE_SOURCE_DIR}/third_party/unity)

function(modbus_add_test test_name)
    add_executable(${test_name} ${test_name}.c ${UNITY_SOURCES} mock_transport.c)
    target_include_directories(${test_name} PRIVATE ${UNITY_INCLUDE} ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${test_name} PRIVATE modbus_rtu_slave)
    target_compile_options(${test_name} PRIVATE ${MODBUS_WARNING_FLAGS})
    add_test(NAME ${test_name} COMMAND ${test_name})
endfunction()

modbus_add_test(test_crc)
modbus_add_test(test_framing)
modbus_add_test(test_function_codes)
modbus_add_test(test_regmap)
modbus_add_test(test_tcp)
modbus_add_test(fuzz_slave)
