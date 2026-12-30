/**
 * @file demo_device.c
 * @brief Example "simulated device" application: a temperature/humidity
 * sensor with two relay outputs and one door sensor, exposed as a
 * Modbus RTU slave over a POSIX pseudo-terminal (PTY).
 *
 * This is example/demo code, not library code: it shows how an
 * application wires modbus_slave.h up to a concrete transport
 * (pty_transport.h, itself a test harness -- see its header) and a
 * concrete register map. The slave address is 1.
 *
 * The register map, shared with the TCP demo, is in ../demo_map/demo_map.h.
 *
 * Run it, then point examples/tools/modbus_master_test.py (or any Modbus
 * RTU master, e.g. a pyserial/pymodbus client, or socat + mbpoll) at the
 * printed PTY slave path.
 */
#define _XOPEN_SOURCE 600
#define _DEFAULT_SOURCE

#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "demo_map.h"
#include "modbus_slave.h"
#include "pty_transport.h"

static volatile sig_atomic_t g_keep_running = 1;

static void on_sigint(int signum)
{
    (void)signum;
    g_keep_running = 0;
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

    demo_map_init();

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
    cfg.regmap = &demo_map;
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
                demo_map_simulate(t_seconds);
            }

            usleep(100); /* 100 us: fast enough vs. the ~1.75ms RTU silence window */
        }

        modbus_slave_poll(&slave);
    }

    fprintf(stderr, "[device] shutting down\n");
    pty_transport_close(&pty);
    return 0;
}
