/**
 * @file pty_transport.c
 * @brief Implementation of the POSIX PTY test/demo transport.
 */
#define _XOPEN_SOURCE 600
#define _DEFAULT_SOURCE

#include "pty_transport.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(__APPLE__) || defined(__linux__) || defined(__unix__)
#include <sys/ioctl.h>
#include <termios.h>
#endif

int pty_transport_open(pty_transport_t *pty)
{
    int master_fd;
    char *slave_name;

    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0)
    {
        return -1;
    }

    if (grantpt(master_fd) != 0)
    {
        close(master_fd);
        return -1;
    }
    if (unlockpt(master_fd) != 0)
    {
        close(master_fd);
        return -1;
    }

    slave_name = ptsname(master_fd);
    if (slave_name == NULL)
    {
        close(master_fd);
        return -1;
    }

    /* Put the master side into raw mode so no line-discipline processing
     * (echo, canonicalization, CR/LF translation) corrupts the binary
     * Modbus RTU byte stream. */
    {
        struct termios tio;

        if (tcgetattr(master_fd, &tio) == 0)
        {
            cfmakeraw(&tio);
            (void)tcsetattr(master_fd, TCSANOW, &tio);
        }
    }

    pty->master_fd = master_fd;
    (void)strncpy(pty->slave_path, slave_name, sizeof(pty->slave_path) - 1U);
    pty->slave_path[sizeof(pty->slave_path) - 1U] = '\0';

    /* Set the master fd non-blocking so the demo's main loop can poll it
     * alongside the Modbus inter-frame timing without ever stalling. */
    {
        int flags = fcntl(master_fd, F_GETFL, 0);

        (void)fcntl(master_fd, F_SETFL, flags | O_NONBLOCK);
    }

    return 0;
}

void pty_transport_close(pty_transport_t *pty)
{
    if (pty->master_fd >= 0)
    {
        (void)close(pty->master_fd);
        pty->master_fd = -1;
    }
}

static int pty_transmit(void *ctx, const uint8_t *data, size_t len)
{
    pty_transport_t *pty = (pty_transport_t *)ctx;
    size_t written = 0U;

    while (written < len)
    {
        ssize_t n = write(pty->master_fd, &data[written], len - written);

        if (n < 0)
        {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                continue; /* best-effort: spin until the PTY buffer drains */
            }
            return -1;
        }
        written += (size_t)n;
    }

    return 0;
}

static uint32_t pty_get_time_us(void *ctx)
{
    struct timespec ts;

    (void)ctx;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);

    return (uint32_t)(((uint64_t)ts.tv_sec * 1000000ULL) + ((uint64_t)ts.tv_nsec / 1000ULL));
}

modbus_transport_t pty_transport_make(pty_transport_t *pty)
{
    modbus_transport_t t;

    t.transmit = pty_transmit;
    t.get_time_us = pty_get_time_us;
    t.ctx = pty;

    return t;
}

int pty_transport_try_read_byte(pty_transport_t *pty, unsigned char *out)
{
    ssize_t n = read(pty->master_fd, out, 1U);

    if (n == 1)
    {
        return 1;
    }
    if (n == 0)
    {
        return 0;
    }
    if ((errno == EAGAIN) || (errno == EWOULDBLOCK))
    {
        return 0;
    }
    return -1;
}
