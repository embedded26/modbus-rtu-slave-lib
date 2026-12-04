/**
 * @file modbus_crc.h
 * @brief CRC16 (Modbus polynomial 0xA001) computation.
 *
 * Implements the error-check field defined by the Modbus RTU transmission
 * mode. The algorithm, generator polynomial and initial value are fixed by
 * the Modbus Application Protocol / Serial Line specifications published by
 * the Modbus Organization and are reproduced here from scratch (no vendored
 * third-party CRC source).
 *
 * MISRA-influenced: no dynamic allocation, no recursion, bounded loops,
 * explicit fixed-width types only.
 */
#ifndef MODBUS_CRC_H
#define MODBUS_CRC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Compute the Modbus RTU CRC16 over a buffer.
 *
 * @param data   Pointer to the byte buffer. Must not be NULL if len > 0.
 * @param len    Number of bytes in @p data to process.
 * @return uint16_t CRC16 value, little-endian on the wire (low byte first,
 *         high byte second) when appended to a Modbus RTU frame.
 */
uint16_t modbus_crc16(const uint8_t *data, size_t len);

/**
 * @brief Incrementally update a running CRC16 with a single byte.
 *
 * Useful for byte-at-a-time interrupt-driven reception where the CRC is
 * accumulated as bytes arrive instead of recomputed over the whole buffer.
 *
 * @param crc    Current CRC16 accumulator (start with MODBUS_CRC16_INIT).
 * @param byte   Next byte to fold into the CRC.
 * @return uint16_t Updated CRC16 accumulator.
 */
uint16_t modbus_crc16_update(uint16_t crc, uint8_t byte);

/** Initial value required by the Modbus RTU CRC16 algorithm. */
#define MODBUS_CRC16_INIT ((uint16_t)0xFFFFU)

#ifdef __cplusplus
}
#endif

#endif /* MODBUS_CRC_H */
