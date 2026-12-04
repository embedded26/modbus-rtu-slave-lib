/**
 * @file demo_device.c
 * @brief Example "simulated device" application: a temperature/humidity
 * sensor with two relay outputs and one door sensor, exposed as a
 * Modbus RTU slave over a POSIX pseudo-terminal (PTY).
 *
 * This is example/demo code, not library code: it shows how an
 * application wires modbus_slave.h up to a concrete transport
 * (pty_transport.h, itself a test harness -- see its header) and a
 * concrete register map.
 *
 * Register map (slave address 1):
 *   Input Registers (FC 0x04, read-only):
 *     addr 0: temperature, signed deci-degrees Celsius (e.g. 235 = 23.5C)
 *     addr 1: humidity, deci-percent relative humidity (e.g. 512 = 51.2%)
 *   Holding Registers (FC 0x03/0x06/0x10, read-write):
 *     addr 0: temperature setpoint, deci-degrees Celsius, range [0, 500]
 *     addr 1: fan speed percent, range [0, 100]
 *   Coils (FC 0x01/0x05/0x0F, read-write):
 *     addr 0: relay 1 (heater)
 *     addr 1: relay 2 (cooler)
 *   Discrete Inputs (FC 0x02, read-only):
 *     addr 0: door sensor (0 = closed, 1 = open)
 *
 * Run it, then point examples/tools/modbus_master_test.py (or any Modbus
 * RTU master, e.g. a pyserial/pymodbus client, or socat + mbpoll) at the
 * printed PTY slave path.
 */
#define _XOPEN_SOURCE 600
#define _DEFAULT_SOURCE

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "modbus_slave.h"
#include "pty_transport.h"

/* --- Register/coil storage -------------------------------------------- */

static uint16_t input_storage[2];   /* temperature, humidity */
static uint16_t holding_storage[2]; /* setpoint, fan speed */
static uint8_t coil_storage[1];     /* relay1 (bit0), relay2 (bit1) */
static uint8_t discrete_storage[1]; /* door sensor (bit0) */

static volatile sig_atomic_t g_keep_running = 1;

static void on_sigint(int signum)
{
    (void)signum;
    g_keep_running = 0;
}

/* --- Application-side validation / change-notification hooks ---------- */

static int validate_setpoint(void *user_ctx, uint16_t address, uint16_t new_value)
{
    (void)user_ctx;
    (void)address;
    return (new_value > 500U) ? 1 : 0; /* reject above 50.0C */
}

static int validate_fan_speed(void *user_ctx, uint16_t address, uint16_t new_value)
{
    (void)user_ctx;
    (void)address;
    return (new_value > 100U) ? 1 : 0; /* reject above 100% */
}

static void on_holding_changed(void *user_ctx, uint16_t address, uint16_t old_value, uint16_t new_value)
{
    (void)user_ctx;
    fprintf(stderr, "[device] holding register %u changed: %u -> %u\n",
            (unsigned)address, (unsigned)old_value, (unsigned)new_value);
}

static void on_relay_changed(void *user_ctx, uint16_t address, uint8_t old_value, uint8_t new_value)
{
    (void)user_ctx;
    fprintf(stderr, "[device] relay %u changed: %u -> %u\n",
            (unsigned)address, (unsigned)old_value, (unsigned)new_value);
}

static modbus_register_block_t input_blocks[] = {
    {0U, 2U, input_storage, 1U, NULL, NULL, NULL}
};

static modbus_register_block_t holding_blocks[] = {
    {0U, 1U, &holding_storage[0], 0U, validate_setpoint, on_holding_changed, NULL},
    {1U, 1U, &holding_storage[1], 0U, validate_fan_speed, on_holding_changed, NULL}
};

static modbus_coil_block_t coil_blocks[] = {
    {0U, 2U, coil_storage, 0U, NULL, on_relay_changed, NULL}
};

static modbus_coil_block_t discrete_blocks[] = {
    {0U, 1U, discrete_storage, 1U, NULL, NULL, NULL}
};

static modbus_regmap_t regmap = {
    holding_blocks, 2U,
    input_blocks, 1U,
    coil_blocks, 1U,
    discrete_blocks, 1U
};

/** Update the simulated sensor readings a little each tick. */
static void simulate_sensors(double t_seconds)
{
    double temp;
    double humidity;

    /* Deterministic, dependency-free "sensor" model: slow sine waves. */
    temp = 22.0 + (4.0 * sin(t_seconds / 10.0));
    humidity = 50.0 + (10.0 * sin(t_seconds / 17.0));

    input_storage[0] = (uint16_t)(int16_t)(temp * 10.0);
    input_storage[1] = (uint16_t)(humidity * 10.0);
}

int main(void)
{
    modbus_slave_t slave;
    modbus_slave_config_t cfg;
    pty_transport_t pty;
    struct timespec start_ts;
    uint32_t poll_tick = 0U;

    (void)signal(SIGINT, on_sigint);
    (void)signal(SIGTERM, on_sigint);

    memset(input_storage, 0, sizeof(input_storage));
    memset(holding_storage, 0, sizeof(holding_storage));
    memset(coil_storage, 0, sizeof(coil_storage));
    memset(discrete_storage, 0, sizeof(discrete_storage));

    holding_storage[0] = 220U; /* default setpoint 22.0C */
    holding_storage[1] = 40U;  /* default fan speed 40% */

    if (pty_transport_open(&pty) != 0)
    {
        fprintf(stderr, "Failed to open PTY\n");
        return 1;
    }

    fprintf(stdout, "MODBUS_PTY_PATH=%s\n", pty.slave_path);
    fflush(stdout);
    fprintf(stderr, "[device] Modbus RTU slave listening on %s (slave address 1, 19200 8N1)\n",
            pty.slave_path);

    cfg.slave_address = 1U;
    cfg.regmap = &regmap;
    cfg.transport = pty_transport_make(&pty);
    cfg.baud_rate = 19200U;
    cfg.bits_per_char = 11U;

    if (modbus_slave_init(&slave, &cfg) != MODBUS_SLAVE_OK)
    {
        fprintf(stderr, "modbus_slave_init failed\n");
        pty_transport_close(&pty);
        return 1;
    }

    clock_gettime(CLOCK_MONOTONIC, &start_ts);

    while (g_keep_running)
    {
        unsigned char byte;
        int rc = pty_transport_try_read_byte(&pty, &byte);

        if (rc == 1)
        {
            modbus_slave_on_byte_received(&slave, byte);
        }
        else if (rc < 0)
        {
            /* A PTY (unlike a real UART) can transiently report EIO when
             * no process currently has the slave end open (e.g. between
             * two separate test-master connections); this is an artifact
             * of the test harness, not a real device fault, so the demo
             * stays up and keeps waiting rather than exiting. */
            usleep(1000);
        }
        else
        {
            /* No byte ready right now: service timing-driven state and
             * the sensor simulation, then yield briefly. */
            modbus_slave_poll(&slave);

            poll_tick++;
            if ((poll_tick % 2000U) == 0U)
            {
                struct timespec now_ts;
                double t_seconds;

                clock_gettime(CLOCK_MONOTONIC, &now_ts);
                t_seconds = (double)(now_ts.tv_sec - start_ts.tv_sec) +
                            ((double)(now_ts.tv_nsec - start_ts.tv_nsec) / 1.0e9);
                simulate_sensors(t_seconds);
            }

            usleep(100); /* 100 us: fast enough vs. the ~1.75ms RTU silence window */
        }

        modbus_slave_poll(&slave);
    }

    fprintf(stderr, "[device] shutting down\n");
    pty_transport_close(&pty);
    return 0;
}
