/**
 * @file test_helpers.h
 * @brief Shared helpers for feeding frames into a modbus_slave_t under
 * test using the deterministic mock_transport.
 */
#ifndef TEST_HELPERS_H
#define TEST_HELPERS_H

#include <string.h>

#include "modbus_slave.h"
#include "modbus_crc.h"
#include "mock_transport.h"

/**
 * @brief Feed a PDU-without-CRC frame (address + function + data) into
 * the engine byte-by-byte, append a correct CRC, then advance the mock
 * clock past the inter-frame silence threshold and poll so the engine
 * processes it. The transport's captured response (if any) ends up in
 * mock->tx_buf[0 .. mock->tx_len).
 */
static inline void feed_frame_bytes(modbus_slave_t *inst, mock_transport_state_t *mock,
                                    const uint8_t *addr_func_data, size_t len)
{
    uint8_t frame[MODBUS_RTU_MAX_ADU_SIZE];
    uint16_t crc;
    size_t i;

    (void)memcpy(frame, addr_func_data, len);
    crc = modbus_crc16(frame, len);
    frame[len] = (uint8_t)(crc & 0xFFU);
    frame[len + 1U] = (uint8_t)(crc >> 8);

    for (i = 0U; i < (len + 2U); i++)
    {
        modbus_slave_on_byte_received(inst, frame[i]);
    }

    mock_transport_advance_us(mock, inst->t3_5_us + 100U);
    modbus_slave_poll(inst);
}

/** Same as feed_frame_bytes but allows injecting a deliberately wrong CRC
 * (the two trailing bytes passed in verbatim instead of being computed). */
static inline void feed_frame_bytes_raw(modbus_slave_t *inst, mock_transport_state_t *mock,
                                        const uint8_t *raw_frame, size_t total_len)
{
    size_t i;

    for (i = 0U; i < total_len; i++)
    {
        modbus_slave_on_byte_received(inst, raw_frame[i]);
    }

    mock_transport_advance_us(mock, inst->t3_5_us + 100U);
    modbus_slave_poll(inst);
}

#endif /* TEST_HELPERS_H */
