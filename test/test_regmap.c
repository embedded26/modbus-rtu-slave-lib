/**
 * @file test_regmap.c
 * @brief Direct unit tests of the register/coil map accessors, including
 * block-boundary and gap handling, independent of the protocol engine.
 */
#include "unity.h"
#include "modbus_regmap.h"
#include <string.h>

static uint16_t block_a_storage[4];
static uint16_t block_b_storage[4];

/* block_a: addresses 0-3, block_b: addresses 10-13 (gap 4-9). Contiguous
 * pair for the "spans-blocks" test: block_c immediately follows block_a. */
static uint16_t block_c_storage[2];

static modbus_register_block_t contiguous_blocks[] = {
    {0U, 4U, block_a_storage, 0U, NULL, NULL, NULL},
    {4U, 2U, block_c_storage, 0U, NULL, NULL, NULL},
    {10U, 4U, block_b_storage, 1U, NULL, NULL, NULL} /* read-only */
};

static void reset_storage(void)
{
    memset(block_a_storage, 0, sizeof(block_a_storage));
    memset(block_b_storage, 0, sizeof(block_b_storage));
    memset(block_c_storage, 0, sizeof(block_c_storage));
}

static void test_read_within_single_block(void)
{
    uint16_t out[2];

    reset_storage();
    block_a_storage[1] = 42U;
    block_a_storage[2] = 43U;

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK,
        modbus_regmap_read_registers(contiguous_blocks, 3U, 1U, 2U, out));
    TEST_ASSERT_EQUAL_INT(42, out[0]);
    TEST_ASSERT_EQUAL_INT(43, out[1]);
}

static void test_read_spanning_two_contiguous_blocks(void)
{
    uint16_t out[4];

    reset_storage();
    block_a_storage[3] = 99U;   /* address 3, last of block_a */
    block_c_storage[0] = 100U;  /* address 4, first of block_c */

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK,
        modbus_regmap_read_registers(contiguous_blocks, 3U, 3U, 2U, out));
    TEST_ASSERT_EQUAL_INT(99, out[0]);
    TEST_ASSERT_EQUAL_INT(100, out[1]);
}

static void test_read_spanning_a_gap_fails(void)
{
    uint16_t out[8];

    reset_storage();
    /* Range 2..11 crosses the gap between block_c (ends at address 5)
     * and block_b (starts at address 10): addresses 6-9 are unmapped. */
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
        modbus_regmap_read_registers(contiguous_blocks, 3U, 2U, 10U, out));
}

static void test_read_unmapped_address_fails(void)
{
    uint16_t out[1];

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
        modbus_regmap_read_registers(contiguous_blocks, 3U, 999U, 1U, out));
}

static void test_write_to_read_only_block_fails(void)
{
    reset_storage();
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_READ_ONLY,
        modbus_regmap_write_register(contiguous_blocks, 3U, 10U, 5U));
    TEST_ASSERT_EQUAL_INT(0, block_b_storage[0]);
}

static void test_write_register_updates_storage(void)
{
    reset_storage();
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK,
        modbus_regmap_write_register(contiguous_blocks, 3U, 0U, 1234U));
    TEST_ASSERT_EQUAL_INT(1234, block_a_storage[0]);
}

/* --- Coils ------------------------------------------------------------ */

static uint8_t coil_bits[2]; /* 16 coils */
static modbus_coil_block_t coil_blocks[] = {
    {0U, 16U, coil_bits, 0U, NULL, NULL, NULL}
};

static void test_coil_read_write_roundtrip(void)
{
    uint8_t v;

    memset(coil_bits, 0, sizeof(coil_bits));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK, modbus_regmap_write_coil(coil_blocks, 1U, 5U, 1U));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK, modbus_regmap_read_coil(coil_blocks, 1U, 5U, &v));
    TEST_ASSERT_EQUAL_INT(1, v);

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK, modbus_regmap_read_coil(coil_blocks, 1U, 4U, &v));
    TEST_ASSERT_EQUAL_INT(0, v); /* neighboring bit untouched */
}

static void test_coil_bulk_read_packs_correctly(void)
{
    uint8_t out[2] = {0xFFU, 0xFFU};

    memset(coil_bits, 0, sizeof(coil_bits));
    coil_bits[0] = 0x0FU; /* coils 0-3 on, 4-7 off */

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK,
        modbus_regmap_read_coils(coil_blocks, 1U, 0U, 8U, out));
    TEST_ASSERT_EQUAL_INT(0x0F, out[0]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_read_within_single_block);
    RUN_TEST(test_read_spanning_two_contiguous_blocks);
    RUN_TEST(test_read_spanning_a_gap_fails);
    RUN_TEST(test_read_unmapped_address_fails);
    RUN_TEST(test_write_to_read_only_block_fails);
    RUN_TEST(test_write_register_updates_storage);
    RUN_TEST(test_coil_read_write_roundtrip);
    RUN_TEST(test_coil_bulk_read_packs_correctly);
    return UNITY_END();
}
