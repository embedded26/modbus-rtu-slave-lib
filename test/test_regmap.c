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

static uint8_t fixed_bits[1];
static uint8_t odd_bits[1];
static int changes;
static uint16_t changed_address;
static uint8_t changed_from;
static uint8_t changed_to;

static void on_coil_change(void *user_ctx, uint16_t address, uint8_t old_value, uint8_t new_value)
{
    (void)user_ctx;
    changes++;
    changed_address = address;
    changed_from = old_value;
    changed_to = new_value;
}

static int reject_odd_addresses(void *user_ctx, uint16_t address, uint8_t new_value)
{
    (void)user_ctx;
    (void)new_value;
    return (int)(address % 2U);
}

/* Coils 0-7 report changes, 8-15 are read-only, 16-23 refuse odd addresses. */
static const modbus_coil_block_t mixed_coils[] = {
    {0U, 8U, coil_bits, 0U, NULL, on_coil_change, NULL},
    {8U, 8U, fixed_bits, 1U, NULL, NULL, NULL},
    {16U, 8U, odd_bits, 0U, reject_odd_addresses, NULL, NULL}
};

static void test_coil_change_reports_old_and_new_value(void)
{
    memset(coil_bits, 0, sizeof(coil_bits));
    changes = 0;

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK, modbus_regmap_write_coil(mixed_coils, 3U, 3U, 1U));
    TEST_ASSERT_EQUAL_INT(1, changes);
    TEST_ASSERT_EQUAL_INT(3, changed_address);
    TEST_ASSERT_EQUAL_INT(0, changed_from);
    TEST_ASSERT_EQUAL_INT(1, changed_to);

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK, modbus_regmap_write_coil(mixed_coils, 3U, 3U, 0U));
    TEST_ASSERT_EQUAL_INT(2, changes);
    TEST_ASSERT_EQUAL_INT(1, changed_from);
    TEST_ASSERT_EQUAL_INT(0, changed_to);
}

static void test_refused_coil_writes_change_nothing(void)
{
    const uint8_t ones[2] = {0xFFU, 0xFFU};

    memset(coil_bits, 0, sizeof(coil_bits));
    memset(fixed_bits, 0, sizeof(fixed_bits));
    memset(odd_bits, 0, sizeof(odd_bits));
    changes = 0;

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_READ_ONLY,
                          modbus_regmap_write_coil(mixed_coils, 3U, 8U, 1U));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_REJECTED_VALUE,
                          modbus_regmap_write_coil(mixed_coils, 3U, 17U, 1U));
    /* Starts in a writable block and ends in the read-only one. */
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_READ_ONLY,
                          modbus_regmap_write_coils(mixed_coils, 3U, 4U, 8U, ones));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_REJECTED_VALUE,
                          modbus_regmap_write_coils(mixed_coils, 3U, 16U, 2U, ones));

    TEST_ASSERT_EQUAL_INT(0, coil_bits[0]);
    TEST_ASSERT_EQUAL_INT(0, fixed_bits[0]);
    TEST_ASSERT_EQUAL_INT(0, odd_bits[0]);
    TEST_ASSERT_EQUAL_INT(0, changes);
}

static void test_missing_arguments_are_refused(void)
{
    uint16_t value = 0U;
    uint8_t bit = 0U;

    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
                          modbus_regmap_read_registers(contiguous_blocks, 3U, 0U, 1U, NULL));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
                          modbus_regmap_read_registers(contiguous_blocks, 3U, 0U, 0U, &value));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
                          modbus_regmap_write_registers(contiguous_blocks, 3U, 0U, 1U, NULL));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
                          modbus_regmap_read_coils(coil_blocks, 1U, 0U, 1U, NULL));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
                          modbus_regmap_write_coils(coil_blocks, 1U, 0U, 1U, NULL));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
                          modbus_regmap_read_registers(NULL, 0U, 0U, 1U, &value));
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_ERR_BAD_ADDRESS,
                          modbus_regmap_read_coil(NULL, 0U, 0U, &bit));
}

static void test_every_block_of_a_large_map_is_found(void)
{
    static uint16_t values[300];
    static modbus_register_block_t blocks[300];
    uint16_t out = 0U;
    uint16_t i;

    for (i = 0U; i < 300U; i++)
    {
        values[i] = i;
        blocks[i].start_address = (uint16_t)(i * 2U);
        blocks[i].count = 1U;
        blocks[i].storage = &values[i];
    }
    TEST_ASSERT_EQUAL_INT(MODBUS_REGMAP_OK, modbus_regmap_read_registers(blocks, 300U, 598U, 1U, &out));
    TEST_ASSERT_EQUAL_INT(299U, out);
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
    RUN_TEST(test_coil_change_reports_old_and_new_value);
    RUN_TEST(test_refused_coil_writes_change_nothing);
    RUN_TEST(test_missing_arguments_are_refused);
    RUN_TEST(test_every_block_of_a_large_map_is_found);
    return UNITY_END();
}
