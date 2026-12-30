/**
 * @file modbus_pdu.h
 * @brief Internal: execute one Modbus request, whatever line it came from.
 *
 * Not part of the public API. A PDU is the function code and its data. The
 * address and the checksum (RTU) or the header (TCP) belong to the caller.
 */
#ifndef MODBUS_PDU_H
#define MODBUS_PDU_H

#include <stddef.h>
#include <stdint.h>

#include "modbus_regmap.h"

/** Largest PDU on every kind of line, per the application protocol. */
#define MODBUS_MAX_PDU_SIZE ((size_t)253U)

/**
 * @brief Execute a request PDU and build the response PDU.
 *
 * @param regmap   Register map to read and write.
 * @param req      Request PDU (req[0] = function code).
 * @param req_len  Length of the request PDU, 1 to MODBUS_MAX_PDU_SIZE.
 * @param tx       Response PDU, room for MODBUS_MAX_PDU_SIZE bytes. tx[0] is the
 *                 function code, with the high bit set for an exception.
 *                 Must not overlap req.
 * @return size_t  Length of the response PDU, at least 2.
 */
size_t modbus_pdu_dispatch(const modbus_regmap_t *regmap, const uint8_t *req, size_t req_len, uint8_t *tx);

#endif /* MODBUS_PDU_H */
