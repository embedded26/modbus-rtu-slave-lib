if(UNIX)
    add_executable(modbus_pty_demo
        pty_demo/demo_device.c
        pty_demo/pty_transport.c
        demo_map/demo_map.c
    )
    add_executable(modbus_tcp_demo
        tcp_demo/demo_server.c
        demo_map/demo_map.c
    )
    foreach(demo modbus_pty_demo modbus_tcp_demo)
        target_include_directories(${demo} PRIVATE demo_map)
        target_link_libraries(${demo} PRIVATE modbus_rtu_slave m)
        target_compile_options(${demo} PRIVATE ${MODBUS_WARNING_FLAGS})
    endforeach()
else()
    message(STATUS "Demo programs skipped: they need POSIX pseudo-terminals and sockets (UNIX-like host)")
endif()
