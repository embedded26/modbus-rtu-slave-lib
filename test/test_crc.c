/**
 * @file test_crc.c
 * @brief CRC16 unit tests against known Modbus CRC16 test vectors.
 *
 * The vectors below reproduce example request frames commonly used in
 * Modbus application notes and tutorials to illustrate the CRC16
 * calculation (e.g. a "Read Holding Registers" request for 10 registers
 * starting at address 0, and the classic "Read Coils"/"Write Multiple
 * Coils" worked examples addressed to slave 0x11). Each CRC was
 * independently cross-checked against a second, separately written
 * reference implementation of the same reflected CRC-16/MODBUS algorithm
 * before being hard-coded here.
 */
#include "unity.h"
#include "modbus_crc.h"

static void test_crc_known_vector_read_holding_registers(void)
{
    uint8_t frame[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};
    uint16_t crc = modbus_crc16(frame, sizeof(frame));

    TEST_ASSERT_EQUAL_HEX16(0xCDC5, crc);
}

static void test_crc_known_vector_read_holding_registers_2(void)
{
    uint8_t frame[] = {0x01, 0x03, 0x00, 0x6B, 0x00, 0x03};
    uint16_t crc = modbus_crc16(frame, sizeof(frame));

    TEST_ASSERT_EQUAL_HEX16(0x1774, crc);
}

static void test_crc_known_vector_different_slave_address(void)
{
    uint8_t frame[] = {0x11, 0x03, 0x00, 0x6B, 0x00, 0x03};
    uint16_t crc = modbus_crc16(frame, sizeof(frame));

    TEST_ASSERT_EQUAL_HEX16(0x8776, crc);
}

static void test_crc_known_vector_write_single_coil(void)
{
    uint8_t frame[] = {0x01, 0x05, 0x00, 0xAC, 0xFF, 0x00};
    uint16_t crc = modbus_crc16(frame, sizeof(frame));

    TEST_ASSERT_EQUAL_HEX16(0x1B4C, crc);
}

static void test_crc_known_vector_read_coils(void)
{
    /* Classic Modbus application-note example: slave 0x11, Read Coils
     * starting at 0x0013 for 0x0025 coils. */
    uint8_t frame[] = {0x11, 0x01, 0x00, 0x13, 0x00, 0x25};
    uint16_t crc = modbus_crc16(frame, sizeof(frame));

    TEST_ASSERT_EQUAL_HEX16(0x840E, crc);
}

static void test_crc_known_vector_write_multiple_coils(void)
{
    uint8_t frame[] = {0x11, 0x0F, 0x00, 0x13, 0x00, 0x0A, 0x02, 0xCD, 0x01};
    uint16_t crc = modbus_crc16(frame, sizeof(frame));

    TEST_ASSERT_EQUAL_HEX16(0x0BBF, crc);
}

static void test_crc_empty_buffer_returns_init_value(void)
{
    uint16_t crc = modbus_crc16(NULL, 0U);

    TEST_ASSERT_EQUAL_HEX16(MODBUS_CRC16_INIT, crc);
}

static void test_crc_incremental_matches_bulk(void)
{
    uint8_t frame[] = {0x11, 0x0F, 0x00, 0x13, 0x00, 0x0A, 0x02, 0xCD, 0x01};
    uint16_t bulk_crc = modbus_crc16(frame, sizeof(frame));
    uint16_t incr_crc = MODBUS_CRC16_INIT;
    size_t i;

    for (i = 0U; i < sizeof(frame); i++)
    {
        incr_crc = modbus_crc16_update(incr_crc, frame[i]);
    }

    TEST_ASSERT_EQUAL_HEX16(bulk_crc, incr_crc);
}

static void test_crc_single_bit_corruption_changes_crc(void)
{
    uint8_t good_frame[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};
    uint8_t bad_frame[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0B}; /* qty off by one */

    uint16_t good_crc = modbus_crc16(good_frame, sizeof(good_frame));
    uint16_t bad_crc = modbus_crc16(bad_frame, sizeof(bad_frame));

    TEST_ASSERT_TRUE(good_crc != bad_crc);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc_known_vector_read_holding_registers);
    RUN_TEST(test_crc_known_vector_read_holding_registers_2);
    RUN_TEST(test_crc_known_vector_different_slave_address);
    RUN_TEST(test_crc_known_vector_write_single_coil);
    RUN_TEST(test_crc_known_vector_read_coils);
    RUN_TEST(test_crc_known_vector_write_multiple_coils);
    RUN_TEST(test_crc_empty_buffer_returns_init_value);
    RUN_TEST(test_crc_incremental_matches_bulk);
    RUN_TEST(test_crc_single_bit_corruption_changes_crc);
    return UNITY_END();
}
