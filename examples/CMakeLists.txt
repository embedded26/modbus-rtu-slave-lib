if(UNIX)
    add_executable(modbus_pty_demo
        pty_demo/demo_device.c
        pty_demo/pty_transport.c
    )
    target_link_libraries(modbus_pty_demo PRIVATE modbus_rtu_slave m)
    target_compile_options(modbus_pty_demo PRIVATE ${MODBUS_WARNING_FLAGS})
else()
    message(STATUS "modbus_pty_demo example skipped: requires a POSIX PTY API (UNIX-like host)")
endif()
