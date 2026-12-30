/**
 * @file modbus_tcp.h
 * @brief Modbus TCP server front end for the register map in modbus_regmap.h.
 *
 * The library does not open sockets. The application accepts connections
 * with whatever network stack it has (lwIP, POSIX sockets, a W5500, ...),
 * keeps one modbus_tcp_conn_t per connection and passes the received bytes to
 * modbus_tcp_receive(), in pieces of any size. The function finds the
 * requests in the stream, executes them and sends the answers through a
 * callback. It never waits, allocates no memory and needs no clock.
 *
 * One register map can serve any number of TCP connections and RTU slaves.
 * The map has no lock: make all calls that use it from one task or main
 * loop, or guard them with one lock.
 *
 * Modbus TCP has no authentication or encryption, see docs/security.md.
 */
#ifndef MODBUS_TCP_H
#define MODBUS_TCP_H

#include <stddef.h>
#include <stdint.h>

#include "modbus_regmap.h"

#ifdef __cplusplus
extern "C" {
#endif

/** TCP port registered for Modbus. */
#define MODBUS_TCP_PORT ((uint16_t)502U)

/** Largest message: 7 bytes of header and 253 bytes of PDU. */
#define MODBUS_TCP_MAX_ADU_SIZE ((size_t)260U)

typedef enum modbus_tcp_status_e
{
    MODBUS_TCP_OK = 0,
    MODBUS_TCP_ERR_INVALID_ARG = 1,
    /** The connection cannot be used any more. The application must close it. */
    MODBUS_TCP_ERR_CLOSE = 2
} modbus_tcp_status_t;

/** @brief Configuration of one connection. */
typedef struct modbus_tcp_config_s
{
    const modbus_regmap_t *regmap; /**< Register map (not owned/copied). */

    /**
     * Send one whole response on the connection. The function must take all
     * @p len bytes, by sending or by queueing a copy, because @p data is
     * reused after it returns. If it cannot, it returns non-zero, and
     * modbus_tcp_receive() then asks for the connection to be closed: after
     * half a response the client could not find the start of the next one.
     * It must not call modbus_tcp_receive() or modbus_tcp_init() for the
     * same connection.
     *
     * @return 0 on success, non-zero on failure.
     */
    int (*send)(void *ctx, const uint8_t *data, size_t len);

    void *ctx; /**< Passed to send(), such as a socket. May be NULL. */
} modbus_tcp_config_t;

/**
 * @brief One TCP connection. Declare it statically or on the stack. The
 * counters may be read; all other fields are private.
 */
typedef struct modbus_tcp_conn_s
{
    modbus_tcp_config_t config;

    uint8_t rx_buf[MODBUS_TCP_MAX_ADU_SIZE];
    size_t rx_len;
    uint8_t tx_buf[MODBUS_TCP_MAX_ADU_SIZE];
    int closed; /**< Set once MODBUS_TCP_ERR_CLOSE has been returned. */

    uint32_t stat_frames_received;  /**< Complete messages, including the discarded ones. */
    uint32_t stat_frames_ok;        /**< Requests executed without an exception. */
    uint32_t stat_exceptions_sent;  /**< Requests answered with an exception. */
    uint32_t stat_frames_discarded; /**< Messages of another protocol, not answered. */
} modbus_tcp_conn_t;

/**
 * @brief Prepare a connection. Call it for every newly accepted connection,
 * also when its modbus_tcp_conn_t was used before.
 *
 * @return MODBUS_TCP_OK, or MODBUS_TCP_ERR_INVALID_ARG if a pointer, the
 *         register map or send() is missing.
 */
modbus_tcp_status_t modbus_tcp_init(modbus_tcp_conn_t *conn, const modbus_tcp_config_t *config);

/**
 * @brief Process received bytes, and answer every request they complete.
 *
 * TCP is a stream: a call may bring part of a request or several requests.
 * Requests are answered in the order in which they arrive, each with the
 * transaction and unit identifier of the request. The unit identifier is not
 * checked, because a TCP server is addressed by its IP address.
 *
 * @return MODBUS_TCP_OK, also if a request is still incomplete.
 *         MODBUS_TCP_ERR_CLOSE if the header has an impossible length, so that
 *         the next request cannot be found, or if send() failed. The
 *         rest of the data is then ignored, as is everything until the next
 *         modbus_tcp_init().
 *         MODBUS_TCP_ERR_INVALID_ARG if conn is NULL, or data is NULL while
 *         len is not 0.
 */
modbus_tcp_status_t modbus_tcp_receive(modbus_tcp_conn_t *conn, const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* MODBUS_TCP_H */
