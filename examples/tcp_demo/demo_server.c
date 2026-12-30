/**
 * @file demo_server.c
 * @brief Example Modbus TCP server on POSIX sockets, for several clients at
 * the same time. It serves the simulated device in ../demo_map/demo_map.h.
 *
 *   modbus_tcp_demo [port] [address]
 *
 * The defaults are port 1502, because the registered port 502 needs extra
 * rights on most systems, and address 127.0.0.1. Modbus has no access
 * control: give another address only on a network where every device may
 * write to this one.
 *
 * This is example code. It shows what the application must add to
 * modbus_tcp.h: accept connections, limit their number, read, write, close.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "demo_map.h"
#include "modbus_tcp.h"

#define MAX_CLIENTS 4

typedef struct
{
    int fd; /* -1: free */
    unsigned long last_used;
    modbus_tcp_conn_t conn;
} client_t;

static client_t clients[MAX_CLIENTS];
static unsigned long use_counter;

static volatile sig_atomic_t g_keep_running = 1;

static void on_signal(int signum)
{
    (void)signum;
    g_keep_running = 0;
}

/** modbus_tcp_config_t.send: the socket takes the whole response at once, or
 * the client does not read its answers and the connection is given up. */
static int send_response(void *ctx, const uint8_t *data, size_t len)
{
    const client_t *client = ctx;

    return (send(client->fd, data, len, 0) == (ssize_t)len) ? 0 : -1;
}

static void close_client(client_t *client)
{
    fprintf(stderr, "[server] connection %d closed\n", (int)(client - clients));
    close(client->fd);
    client->fd = -1;
}

/** A free place, or the one that has been unused for the longest time, as the
 * Modbus TCP implementation guide recommends. */
static client_t *place_for_new_client(void)
{
    client_t *oldest = &clients[0];
    int i;

    for (i = 0; i < MAX_CLIENTS; i++)
    {
        if (clients[i].fd < 0)
        {
            return &clients[i];
        }
        if (clients[i].last_used < oldest->last_used)
        {
            oldest = &clients[i];
        }
    }
    close_client(oldest);
    return oldest;
}

static void accept_client(int listener)
{
    modbus_tcp_config_t cfg;
    client_t *client;
    int on = 1;
    int fd = accept(listener, NULL, NULL);

    if (fd < 0)
    {
        return; /* the client has already gone */
    }
    if (fcntl(fd, F_SETFL, O_NONBLOCK) != 0)
    {
        close(fd);
        return;
    }
    /* Send answers at once, and notice clients that vanished without a word. */
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    (void)setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));

    client = place_for_new_client();
    client->fd = fd;
    client->last_used = ++use_counter;
    cfg.regmap = &demo_map;
    cfg.send = send_response;
    cfg.ctx = client;
    (void)modbus_tcp_init(&client->conn, &cfg); /* fails only without a map or send() */
    fprintf(stderr, "[server] connection %d opened\n", (int)(client - clients));
}

static void serve_client(client_t *client)
{
    uint8_t data[512];
    ssize_t n = recv(client->fd, data, sizeof(data), 0);

    if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
    {
        return;
    }
    if ((n <= 0) || (modbus_tcp_receive(&client->conn, data, (size_t)n) != MODBUS_TCP_OK))
    {
        close_client(client);
        return;
    }
    client->last_used = ++use_counter;
}

static int open_listener(const char *address, unsigned long port)
{
    struct sockaddr_in addr;
    int on = 1;
    int fd;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, address, &addr.sin_addr) != 1)
    {
        fprintf(stderr, "not an IPv4 address: %s\n", address);
        return -1;
    }

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
    {
        perror("socket");
        return -1;
    }
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    if ((bind(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) || (listen(fd, MAX_CLIENTS) != 0) ||
        (fcntl(fd, F_SETFL, O_NONBLOCK) != 0))
    {
        perror("cannot listen");
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char **argv)
{
    unsigned long port = (argc > 1) ? strtoul(argv[1], NULL, 10) : 1502UL;
    const char *address = (argc > 2) ? argv[2] : "127.0.0.1";
    struct timespec start;
    int listener;
    int i;

    if ((port == 0UL) || (port > 65535UL))
    {
        fprintf(stderr, "usage: %s [port] [address]\n", argv[0]);
        return 2;
    }
    (void)signal(SIGINT, on_signal);
    (void)signal(SIGTERM, on_signal);
    (void)signal(SIGPIPE, SIG_IGN); /* a client that has gone is an error from send() */

    for (i = 0; i < MAX_CLIENTS; i++)
    {
        clients[i].fd = -1;
    }
    demo_map_init();
    listener = open_listener(address, port);
    if (listener < 0)
    {
        return 1;
    }
    printf("MODBUS_TCP_LISTENING=%s:%lu\n", address, port);
    fflush(stdout);
    clock_gettime(CLOCK_MONOTONIC, &start);

    while (g_keep_running)
    {
        struct pollfd fds[MAX_CLIENTS + 1];
        struct timespec now;

        for (i = 0; i < MAX_CLIENTS; i++)
        {
            fds[i].fd = clients[i].fd; /* poll() skips negative ones */
            fds[i].events = POLLIN;
            fds[i].revents = 0;
        }
        fds[MAX_CLIENTS].fd = listener;
        fds[MAX_CLIENTS].events = POLLIN;
        fds[MAX_CLIENTS].revents = 0;

        if (poll(fds, MAX_CLIENTS + 1, 200) < 0)
        {
            continue; /* interrupted by a signal */
        }
        clock_gettime(CLOCK_MONOTONIC, &now);
        demo_map_simulate((double)(now.tv_sec - start.tv_sec) + ((double)(now.tv_nsec - start.tv_nsec) / 1.0e9));

        for (i = 0; i < MAX_CLIENTS; i++)
        {
            if (fds[i].revents != 0)
            {
                serve_client(&clients[i]);
            }
        }
        /* Last, because it may give a place in the list to another client. */
        if (fds[MAX_CLIENTS].revents != 0)
        {
            accept_client(listener);
        }
    }

    for (i = 0; i < MAX_CLIENTS; i++)
    {
        if (clients[i].fd >= 0)
        {
            close_client(&clients[i]);
        }
    }
    close(listener);
    return 0;
}
