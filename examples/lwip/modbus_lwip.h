/**
 * @file modbus_lwip.h
 * @brief Modbus TCP server on the raw interface of lwIP 2.1 or newer.
 *
 * It works with every lwIP network interface, such as Ethernet or a serial
 * line, and with or without an RTOS:
 *
 * - Without an RTOS (NO_SYS=1) lwIP runs in the main loop. Call
 *   modbus_lwip_start() there and use the register map only there.
 * - With an RTOS lwIP runs in its own task. Call modbus_lwip_start() between
 *   LOCK_TCPIP_CORE() and UNLOCK_TCPIP_CORE(), and take the same lock when
 *   another task uses the register map.
 *
 * Never call it, or any other lwIP function, from an interrupt.
 */
#ifndef MODBUS_LWIP_H
#define MODBUS_LWIP_H

#include "lwip/tcp.h"

#include "modbus_tcp.h"

/** Clients served at the same time. The next one replaces the client that has
 * been silent for the longest time, as the Modbus TCP implementation guide
 * recommends. lwIP needs more connections than this, see MEMP_NUM_TCP_PCB in
 * ../stm32f446_tcp/lwipopts.h. */
#ifndef MODBUS_LWIP_MAX_CLIENTS
#define MODBUS_LWIP_MAX_CLIENTS 4
#endif

/** A client that is silent for this long gets a keep-alive probe. After three
 * probes without an answer, 5 seconds apart, its place is free again. */
#ifndef MODBUS_LWIP_KEEP_IDLE_MS
#define MODBUS_LWIP_KEEP_IDLE_MS 10000U
#endif

/** One client. All fields are private, except that the counters in conn may
 * be read while pcb is not NULL. */
typedef struct modbus_lwip_client_s
{
    struct modbus_lwip_server_s *server;
    struct tcp_pcb *pcb;  /* NULL: this place is free */
    struct pbuf *pending; /* received, but waiting until the answers fit into the send buffer */
    int peer_closed;      /* the client sends nothing more, but may still wait for answers */
    uint32_t last_used;
    modbus_tcp_conn_t conn;
} modbus_lwip_client_t;

/** The server. Declare it statically. */
typedef struct modbus_lwip_server_s
{
    const modbus_regmap_t *regmap;
    uint32_t use_counter;
    modbus_lwip_client_t clients[MODBUS_LWIP_MAX_CLIENTS];
} modbus_lwip_server_t;

/**
 * @brief Listen on all addresses of the device.
 *
 * @param server Not in use yet. It must exist as long as lwIP runs.
 * @param regmap Register map (not copied). It may serve RTU at the same time.
 * @param port   Normally MODBUS_TCP_PORT.
 * @return ERR_OK, or the error of lwIP, such as ERR_MEM or ERR_USE.
 */
err_t modbus_lwip_start(modbus_lwip_server_t *server, const modbus_regmap_t *regmap, u16_t port);

/** @brief Number of connected clients. */
unsigned modbus_lwip_client_count(const modbus_lwip_server_t *server);

#endif /* MODBUS_LWIP_H */
