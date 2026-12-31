cmake_minimum_required(VERSION 3.16)

project(modbus_rtu_slave
    VERSION 3.2.0
    DESCRIPTION "Portable, transport-agnostic embedded C Modbus slave library for RTU and TCP"
    LANGUAGES C
)

# Off when another project includes this one, so it gets the library and nothing else.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(MODBUS_IS_TOP_LEVEL ON)
else()
    set(MODBUS_IS_TOP_LEVEL OFF)
endif()

option(MODBUS_BUILD_TESTS "Build the unit test suite" ${MODBUS_IS_TOP_LEVEL})
option(MODBUS_BUILD_EXAMPLES "Build the example applications" ${MODBUS_IS_TOP_LEVEL})
option(MODBUS_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ${MODBUS_IS_TOP_LEVEL})

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(MODBUS_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# Core static library
# ---------------------------------------------------------------------------
add_library(modbus_rtu_slave STATIC
    src/modbus_crc.c
    src/modbus_regmap.c
    src/modbus_slave.c
    src/modbus_pdu.c
    src/modbus_tcp.c
)

target_include_directories(modbus_rtu_slave
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

set(MODBUS_WARNING_FLAGS -Wall -Wextra -Wpedantic -Wshadow)
if(MODBUS_WARNINGS_AS_ERRORS)
    list(APPEND MODBUS_WARNING_FLAGS -Werror)
endif()

target_compile_options(modbus_rtu_slave PRIVATE ${MODBUS_WARNING_FLAGS})

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(MODBUS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif()

# ---------------------------------------------------------------------------
# Examples
# ---------------------------------------------------------------------------
if(MODBUS_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

# ---------------------------------------------------------------------------
# Install rules (optional convenience for downstream consumers)
# ---------------------------------------------------------------------------
include(GNUInstallDirs)

install(TARGETS modbus_rtu_slave
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
