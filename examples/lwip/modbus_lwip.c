/**
 * @file modbus_lwip.c
 * @brief Modbus TCP server on the raw interface of lwIP, see modbus_lwip.h.
 *
 * modbus_tcp_receive() answers at once and cannot wait for space in the send
 * buffer. A client that sends many requests without reading the answers would
 * therefore lose its connection. This file avoids that: it passes on a request
 * only when the longest answer fits. Until then the received data stays
 * unacknowledged in the TCP window, so TCP itself slows the client down.
 */
#include "modbus_lwip.h"

#include <string.h>

#if !LWIP_TCP || !LWIP_CALLBACK_API || !LWIP_TCP_KEEPALIVE
#error "lwipopts.h must set LWIP_TCP, LWIP_CALLBACK_API and LWIP_TCP_KEEPALIVE to 1"
#endif
#if TCP_SND_BUF < 260
#error "TCP_SND_BUF must hold the longest answer, 260 bytes"
#endif
#if MEMP_NUM_TCP_PCB <= MODBUS_LWIP_MAX_CLIENTS
#error "MEMP_NUM_TCP_PCB must be larger than MODBUS_LWIP_MAX_CLIENTS, or no client can be replaced"
#endif

#define KEEP_INTERVAL_MS 5000U
#define KEEP_PROBES 3U

/** The shortest message has 8 bytes, so a piece of 8 bytes completes one
 * request at most and causes one answer at most. */
#define PIECE_SIZE 8U

/** True if the longest answer fits into the send buffer and the segment queue. */
static int has_room_for_answer(const struct tcp_pcb *pcb)
{
    u32_t segment = LWIP_MIN((u32_t)tcp_mss(pcb), (u32_t)pcb->snd_wnd_max / 2U);
    u32_t pbufs;

    if (tcp_sndqueuelen(pcb) == 0U)
    {
        return 1; /* there will never be more room than now */
    }
    if (segment == 0U)
    {
        return 0;
    }
    /* One more at each end, for the part that joins the segment before. */
    pbufs = (MODBUS_TCP_MAX_ADU_SIZE / segment) + 2U;
    return (tcp_sndbuf(pcb) >= MODBUS_TCP_MAX_ADU_SIZE) && ((tcp_sndqueuelen(pcb) + pbufs) <= TCP_SND_QUEUELEN);
}

/** modbus_tcp_config_t.send */
static int send_answer(void *ctx, const uint8_t *data, size_t len)
{
    const modbus_lwip_client_t *client = ctx;

    return (tcp_write(client->pcb, data, (u16_t)len, TCP_WRITE_FLAG_COPY) == ERR_OK) ? 0 : -1;
}

/** Free the place. The connection itself is still open. */
static struct tcp_pcb *release(modbus_lwip_client_t *client)
{
    struct tcp_pcb *pcb = client->pcb;

    tcp_arg(pcb, NULL);
    tcp_recv(pcb, NULL);
    tcp_sent(pcb, NULL);
    tcp_err(pcb, NULL);
    client->pcb = NULL;
    if (client->pending != NULL)
    {
        /* Taken from the window, or tcp_close() would send a reset and the
         * client could lose the answers that are still on their way. */
        tcp_recved(pcb, client->pending->tot_len);
        (void)pbuf_free(client->pending);
        client->pending = NULL;
    }
    return pcb;
}

/** Close after the queued answers. Returns what an lwIP callback must return. */
static err_t close_client(modbus_lwip_client_t *client)
{
    struct tcp_pcb *pcb = release(client);

    /* lwIP finishes the connection alone. If a new client needs the memory
     * before that, this connection goes first. */
    tcp_setprio(pcb, TCP_PRIO_MIN);
    if (tcp_close(pcb) != ERR_OK)
    {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    return ERR_OK;
}

/** Execute the pending requests as far as their answers fit. */
static err_t serve(modbus_lwip_client_t *client)
{
    int usable = 1;
    u16_t taken = 0U;

    while (usable && (client->pending != NULL) && has_room_for_answer(client->pcb))
    {
        uint8_t piece[PIECE_SIZE];
        u16_t len = pbuf_copy_partial(client->pending, piece, PIECE_SIZE, 0U);

        if (len == 0U)
        {
            /* Only empty buffers are left at the end of the chain. */
            (void)pbuf_free(client->pending);
            client->pending = NULL;
            break;
        }
        usable = (modbus_tcp_receive(&client->conn, piece, len) == MODBUS_TCP_OK);
        client->pending = pbuf_free_header(client->pending, len);
        taken = (u16_t)(taken + len);
    }

    if (taken != 0U)
    {
        client->last_used = ++client->server->use_counter;
        tcp_recved(client->pcb, taken);
    }
    if (!usable || (client->peer_closed && (client->pending == NULL)))
    {
        return close_client(client);
    }
    if (taken != 0U)
    {
        /* If this fails, lwIP sends the answers later from its timer. */
        (void)tcp_output(client->pcb);
    }
    return ERR_OK;
}

/** lwIP: data has arrived, or p is NULL and the client has closed its side. */
static err_t on_received(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    modbus_lwip_client_t *client = arg;

    LWIP_UNUSED_ARG(pcb);
    LWIP_UNUSED_ARG(err); /* always ERR_OK */

    if (p == NULL)
    {
        client->peer_closed = 1;
    }
    else if (client->pending != NULL)
    {
        /* lwIP keeps p, offers it again later and drops what follows. This
         * limits the buffers that one client can hold, even if it sends every
         * byte in a segment of its own. */
        return ERR_MEM;
    }
    else
    {
        client->pending = p;
    }
    return serve(client);
}

/** lwIP: the client has acknowledged answers, so there may be room again. */
static err_t on_sent(void *arg, struct tcp_pcb *pcb, u16_t len)
{
    modbus_lwip_client_t *client = arg;

    LWIP_UNUSED_ARG(pcb);
    LWIP_UNUSED_ARG(len);
    return serve(client);
}

/** lwIP: the connection is gone and its pcb is already freed. */
static void on_error(void *arg, err_t err)
{
    modbus_lwip_client_t *client = arg;

    LWIP_UNUSED_ARG(err);
    client->pcb = NULL;
    if (client->pending != NULL)
    {
        (void)pbuf_free(client->pending);
        client->pending = NULL;
    }
}

/** A free place, or the one that has been silent for the longest time. */
static modbus_lwip_client_t *place_for_new_client(modbus_lwip_server_t *server)
{
    modbus_lwip_client_t *oldest = &server->clients[0];
    int i;

    for (i = 0; i < MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        modbus_lwip_client_t *client = &server->clients[i];

        if (client->pcb == NULL)
        {
            return client;
        }
        /* The differences stay right when the counter wraps. */
        if ((server->use_counter - client->last_used) > (server->use_counter - oldest->last_used))
        {
            oldest = client;
        }
    }
    /* A reset frees the memory at once. A normal close would wait for a client
     * that is probably gone. */
    tcp_abort(release(oldest));
    return oldest;
}

static err_t on_accepted(void *arg, struct tcp_pcb *pcb, err_t err)
{
    modbus_lwip_server_t *server = arg;
    modbus_lwip_client_t *client;
    modbus_tcp_config_t config;

    if ((err != ERR_OK) || (pcb == NULL))
    {
        return ERR_VAL; /* lwIP had no memory for the connection */
    }
    /* To allow only certain clients, check pcb->remote_ip here. For another
     * one, call tcp_abort(pcb) and return ERR_ABRT. */

    client = place_for_new_client(server);
    client->server = server;
    client->pcb = pcb;
    client->peer_closed = 0;
    client->last_used = ++server->use_counter;
    config.regmap = server->regmap;
    config.send = send_answer;
    config.ctx = client;
    (void)modbus_tcp_init(&client->conn, &config); /* fails only without a map or send() */

    /* Above the listening socket, so that connections which are only half open
     * never push out a client. */
    tcp_setprio(pcb, TCP_PRIO_NORMAL + 1);
    tcp_nagle_disable(pcb); /* send every answer at once */
    ip_set_option(pcb, SOF_KEEPALIVE);
    pcb->keep_idle = MODBUS_LWIP_KEEP_IDLE_MS;
    pcb->keep_intvl = KEEP_INTERVAL_MS;
    pcb->keep_cnt = KEEP_PROBES;

    tcp_arg(pcb, client);
    tcp_recv(pcb, on_received);
    tcp_sent(pcb, on_sent);
    tcp_err(pcb, on_error);
    return ERR_OK;
}

err_t modbus_lwip_start(modbus_lwip_server_t *server, const modbus_regmap_t *regmap, u16_t port)
{
    struct tcp_pcb *pcb;
    struct tcp_pcb *listener;
    err_t err;

    if ((server == NULL) || (regmap == NULL))
    {
        return ERR_ARG;
    }
    (void)memset(server, 0, sizeof(*server));
    server->regmap = regmap;

    pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (pcb == NULL)
    {
        return ERR_MEM;
    }
    err = tcp_bind(pcb, IP_ANY_TYPE, port);
    if (err != ERR_OK)
    {
        (void)tcp_close(pcb);
        return err;
    }
    listener = tcp_listen_with_backlog_and_err(pcb, MODBUS_LWIP_MAX_CLIENTS, &err);
    if (listener == NULL)
    {
        (void)tcp_close(pcb); /* lwIP leaves it to the caller in this case */
        return err;
    }
    tcp_arg(listener, server);
    tcp_accept(listener, on_accepted);
    return ERR_OK;
}

unsigned modbus_lwip_client_count(const modbus_lwip_server_t *server)
{
    unsigned count = 0U;
    int i;

    for (i = 0; i < MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        count += (server->clients[i].pcb != NULL) ? 1U : 0U;
    }
    return count;
}
