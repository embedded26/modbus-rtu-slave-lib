/**
 * @file modbus_tcp.c
 * @brief Modbus TCP server: finds requests in the byte stream and answers them.
 *
 * Written from "MODBUS Messaging on TCP/IP Implementation Guide" V1.0b.
 * Each message starts with a header, all fields high byte first:
 *
 *   0  transaction identifier (2)  copied into the response
 *   2  protocol identifier (2)     0 for Modbus
 *   4  length (2)                  number of bytes that follow this field
 *   6  unit identifier (1)         copied into the response
 *   7  PDU (1 to 253)
 */
#include "modbus_tcp.h"
#include "modbus_pdu.h"

#include <string.h>

#define PREFIX_LEN ((size_t)6U) /* the header up to and including the length field */
#define HEADER_LEN ((size_t)7U)
#define MIN_LENGTH_FIELD ((size_t)2U) /* unit identifier and function code */
#define MAX_LENGTH_FIELD (MODBUS_MAX_PDU_SIZE + 1U)

/** Value of the length field. Valid once PREFIX_LEN bytes have arrived. */
static size_t length_field(const modbus_tcp_conn_t *conn)
{
    return ((size_t)conn->rx_buf[4] << 8) | (size_t)conn->rx_buf[5];
}

/** Execute the complete message in rx_buf. Returns 0, or non-zero if send() failed. */
static int process_message(modbus_tcp_conn_t *conn)
{
    const uint8_t *rx = conn->rx_buf;
    uint8_t *tx = conn->tx_buf;
    size_t pdu_len;

    conn->stat_frames_received++;

    if ((rx[2] != 0U) || (rx[3] != 0U))
    {
        conn->stat_frames_discarded++;
        return 0;
    }

    pdu_len = modbus_pdu_dispatch(conn->config.regmap, &rx[HEADER_LEN], conn->rx_len - HEADER_LEN, &tx[HEADER_LEN]);
    if ((tx[HEADER_LEN] & 0x80U) != 0U)
    {
        conn->stat_exceptions_sent++;
    }
    else
    {
        conn->stat_frames_ok++;
    }

    (void)memcpy(tx, rx, HEADER_LEN); /* transaction, protocol and unit identifier */
    tx[4] = 0U;                       /* pdu_len + 1 is at most 254 */
    tx[5] = (uint8_t)(pdu_len + 1U);

    return conn->config.send(conn->config.ctx, tx, HEADER_LEN + pdu_len);
}

modbus_tcp_status_t modbus_tcp_init(modbus_tcp_conn_t *conn, const modbus_tcp_config_t *config)
{
    modbus_tcp_config_t copy;

    if ((conn == NULL) || (config == NULL) || (config->regmap == NULL) || (config->send == NULL))
    {
        return MODBUS_TCP_ERR_INVALID_ARG;
    }

    copy = *config; /* first: config may be &conn->config */
    (void)memset(conn, 0, sizeof(*conn));
    conn->config = copy;
    return MODBUS_TCP_OK;
}

modbus_tcp_status_t modbus_tcp_receive(modbus_tcp_conn_t *conn, const uint8_t *data, size_t len)
{
    size_t pos = 0U;

    if ((conn == NULL) || ((data == NULL) && (len != 0U)))
    {
        return MODBUS_TCP_ERR_INVALID_ARG;
    }
    if (conn->closed)
    {
        return MODBUS_TCP_ERR_CLOSE;
    }

    /* Every pass takes at least one byte, because rx_len is always below "want". */
    while (pos < len)
    {
        size_t want = (conn->rx_len < PREFIX_LEN) ? PREFIX_LEN : (PREFIX_LEN + length_field(conn));
        size_t take = want - conn->rx_len;

        if (take > (len - pos))
        {
            take = len - pos;
        }
        (void)memcpy(&conn->rx_buf[conn->rx_len], &data[pos], take);
        conn->rx_len += take;
        pos += take;

        if (conn->rx_len < want)
        {
            break; /* the data is used up */
        }
        if (want == PREFIX_LEN)
        {
            /* Checked before anything behind the length is stored, so that a
             * message always fits into rx_buf. */
            if ((length_field(conn) < MIN_LENGTH_FIELD) || (length_field(conn) > MAX_LENGTH_FIELD))
            {
                conn->closed = 1;
                return MODBUS_TCP_ERR_CLOSE;
            }
            continue;
        }

        if (process_message(conn) != 0)
        {
            conn->closed = 1;
            return MODBUS_TCP_ERR_CLOSE;
        }
        conn->rx_len = 0U;
    }

    return MODBUS_TCP_OK;
}
