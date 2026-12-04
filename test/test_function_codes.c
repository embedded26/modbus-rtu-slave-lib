/**
 * @file test_function_codes.c
 * @brief Happy-path and exception-path tests for every supported Modbus
 * function code (0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0F, 0x10).
 */
#include "unity.h"
#include "test_helpers.h"

#define SLAVE_ADDR 0x01U

/* --- Register/coil storage and validation hooks for the fixture ----- */

static uint16_t holding_storage[10];
static uint16_t readonly_storage[2];
static uint16_t input_storage[5] = {111U, 222U, 333U, 444U, 555U};

static int validate_calls;
static int change_calls;
static uint16_t last_old_value;
static uint16_t last_new_value;
static uint16_t last_changed_address;

static int reject_above_1000(void *user_ctx, uint16_t address, uint16_t new_value)
{
    (void)user_ctx;
    (void)address;
    validate_calls++;
    return (new_value > 1000U) ? 1 : 0;
}

static void record_change(void *user_ctx, uint16_t address, uint16_t old_value, uint16_t new_value)
{
    (void)user_ctx;
    change_calls++;
    last_changed_address = address;
    last_old_value = old_value;
    last_new_value = new_value;
}

static modbus_register_block_t holding_blocks[] = {
    {0U, 10U, holding_storage, 0U, reject_above_1000, record_change, NULL},
    {100U, 2U, readonly_storage, 1U, NULL, NULL, NULL} /* read-only */
};

static modbus_register_block_t input_blocks[] = {
    {0U, 5U, input_storage, 1U, NULL, NULL, NULL}
};

static uint8_t coil_storage[4]; /* 32 coils of headroom, we use 20 */
static uint8_t discrete_storage[2] = {0xA5U, 0x00U}; /* arbitrary fixed pattern */

static int coil_validate_calls;

static int coil_reject_odd(void *user_ctx, uint16_t address, uint8_t new_value)
{
    (void)user_ctx;
    (void)new_value;
    coil_validate_calls++;
    /* Deliberately reject writes to odd addresses, purely to exercise the
     * validation-hook rejection path in a function-code test. */
    return ((address % 2U) == 1U) ? 1 : 0;
}

static modbus_coil_block_t coil_blocks[] = {
    {0U, 20U, coil_storage, 0U, coil_reject_odd, NULL, NULL}
};

static modbus_coil_block_t discrete_blocks[] = {
    {0U, 16U, discrete_storage, 1U, NULL, NULL, NULL}
};

static modbus_regmap_t regmap = {
    holding_blocks, 2U,
    input_blocks, 1U,
    coil_blocks, 1U,
    discrete_blocks, 1U
};

static modbus_slave_t inst;
static mock_transport_state_t mock;

static void setup(void)
{
    modbus_slave_config_t cfg;

    (void)memset(holding_storage, 0, sizeof(holding_storage));
    (void)memset(readonly_storage, 0, sizeof(readonly_storage));
    (void)memset(coil_storage, 0, sizeof(coil_storage));
    validate_calls = 0;
    change_calls = 0;
    coil_validate_calls = 0;
    mock_transport_reset(&mock);

    cfg.slave_address = SLAVE_ADDR;
    cfg.regmap = &regmap;
    cfg.transport = mock_transport_make(&mock);
    cfg.baud_rate = 115200U;
    cfg.bits_per_char = 11U;

    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_OK, modbus_slave_init(&inst, &cfg));
}

/* --- 0x01 Read Coils -------------------------------------------------- */

static void test_fc01_read_coils_happy_path(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x01, 0x00, 0x00, 0x00, 0x08}; /* read 8 coils @0 */

    setup();
    coil_storage[0] = 0x55U; /* 0b01010101 */

    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0x01, mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_buf[2]); /* byte count */
    TEST_ASSERT_EQUAL_INT(0x55, mock.tx_buf[3]);
}

static void test_fc01_read_coils_out_of_range_address(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x01, 0x00, 0xFF, 0x00, 0x08}; /* addr 255, not mapped */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x01 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_ADDRESS, mock.tx_buf[2]);
}

static void test_fc01_read_coils_zero_quantity_is_illegal_value(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x01, 0x00, 0x00, 0x00, 0x00};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x01 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
}

/* --- 0x02 Read Discrete Inputs ---------------------------------------- */

static void test_fc02_read_discrete_inputs_happy_path(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x02, 0x00, 0x00, 0x00, 0x08};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0x02, mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(0xA5, mock.tx_buf[3]);
}

/* --- 0x03 Read Holding Registers --------------------------------------- */

static void test_fc03_read_holding_registers_happy_path(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x03, 0x00, 0x00, 0x00, 0x03};

    setup();
    holding_storage[0] = 0x1234U;
    holding_storage[1] = 0x5678U;
    holding_storage[2] = 0x9ABCU;

    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0x03, mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(6, mock.tx_buf[2]);
    TEST_ASSERT_EQUAL_INT(0x12, mock.tx_buf[3]);
    TEST_ASSERT_EQUAL_INT(0x34, mock.tx_buf[4]);
    TEST_ASSERT_EQUAL_INT(0x9A, mock.tx_buf[7]);
    TEST_ASSERT_EQUAL_INT(0xBC, mock.tx_buf[8]);
}

static void test_fc03_read_too_many_registers_is_illegal_value(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x03, 0x00, 0x00, 0x00, 0x7E}; /* 126 > max 125 */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x03 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
}

/* --- 0x04 Read Input Registers ------------------------------------------ */

static void test_fc04_read_input_registers_happy_path(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x04, 0x00, 0x00, 0x00, 0x02};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0x04, mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT((111U >> 8), mock.tx_buf[3]);
    TEST_ASSERT_EQUAL_INT((111U & 0xFFU), mock.tx_buf[4]);
}

/* --- 0x05 Write Single Coil --------------------------------------------- */

static void test_fc05_write_single_coil_on_happy_path(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x05, 0x00, 0x00, 0xFF, 0x00}; /* addr 0 (even -> accepted) */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0x05, mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_MEMORY(req, mock.tx_buf, sizeof(req)); /* echoes request */
    TEST_ASSERT_EQUAL_INT(1, coil_storage[0] & 0x01);
}

static void test_fc05_write_single_coil_bad_value_is_illegal_value(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x05, 0x00, 0x00, 0x12, 0x34}; /* neither 0xFF00 nor 0x0000 */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x05 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
}

static void test_fc05_write_single_coil_rejected_by_validator(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x05, 0x00, 0x01, 0xFF, 0x00}; /* addr 1 is odd -> rejected */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x05 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
    TEST_ASSERT_EQUAL_INT(1, coil_validate_calls);
}

/* --- 0x06 Write Single Register ------------------------------------------ */

static void test_fc06_write_single_register_happy_path_invokes_callbacks(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x06, 0x00, 0x02, 0x00, 0x64}; /* addr 2 = 100 */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_MEMORY(req, mock.tx_buf, sizeof(req));
    TEST_ASSERT_EQUAL_INT(100, holding_storage[2]);
    TEST_ASSERT_EQUAL_INT(1, validate_calls);
    TEST_ASSERT_EQUAL_INT(1, change_calls);
    TEST_ASSERT_EQUAL_INT(2, last_changed_address);
    TEST_ASSERT_EQUAL_INT(0, last_old_value);
    TEST_ASSERT_EQUAL_INT(100, last_new_value);
}

static void test_fc06_write_single_register_rejected_by_validator(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x06, 0x00, 0x02, 0x27, 0x10}; /* 0x2710 = 10000 > 1000 */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x06 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
    TEST_ASSERT_EQUAL_INT(0, holding_storage[2]); /* unchanged */
}

static void test_fc06_write_to_read_only_block_is_illegal_data_address(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x06, 0x00, 0x64, 0x00, 0x01}; /* addr 100 is read-only */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x06 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_ADDRESS, mock.tx_buf[2]);
}

/* --- 0x0F Write Multiple Coils ------------------------------------------- */

static void test_fc0f_write_multiple_coils_happy_path(void)
{
    /* Write 4 coils starting at address 4 (all even/odd mixed, but 4..7
     * includes odd addresses 5 and 7 which the validator rejects -- so
     * use an all-even-friendly range by writing to addresses 10..11 only
     * via quantity 2 to keep this a clean happy-path test. */
    uint8_t req[] = {SLAVE_ADDR, 0x0F, 0x00, 0x0A, 0x00, 0x02, 0x01, 0x00}; /* coils 10,11 -> both 0 is fine except 11 is odd->rejected */

    setup();
    /* Addresses 10 (even) and 11 (odd) -- the odd one would be rejected
     * by the validator, so restrict this happy-path test to a single
     * even coil instead to keep the assertions focused on FC 0x0F
     * mechanics rather than the validator. */
    {
        uint8_t single_even_req[] = {SLAVE_ADDR, 0x0F, 0x00, 0x0A, 0x00, 0x01, 0x01, 0x01}; /* coil 10 = 1 */

        feed_frame_bytes(&inst, &mock, single_even_req, sizeof(single_even_req));
    }

    TEST_ASSERT_EQUAL_INT(0x0F, mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(0x00, mock.tx_buf[2]);
    TEST_ASSERT_EQUAL_INT(0x0A, mock.tx_buf[3]);
    TEST_ASSERT_EQUAL_INT(0x00, mock.tx_buf[4]);
    TEST_ASSERT_EQUAL_INT(0x01, mock.tx_buf[5]);
    TEST_ASSERT_EQUAL_INT(1, (coil_storage[10 / 8] >> (10 % 8)) & 0x01);
    (void)req;
}

static void test_fc0f_write_multiple_coils_bad_byte_count_is_illegal_value(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x0F, 0x00, 0x00, 0x00, 0x08, 0x02, 0xFF, 0x00}; /* byte_count should be 1 for 8 coils */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x0F | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
}

static void test_fc0f_write_multiple_coils_partial_rejection_is_atomic(void)
{
    /* Coils 0 (even, accepted) and 1 (odd, rejected): the whole write
     * must be rejected and NEITHER coil changed. */
    uint8_t req[] = {SLAVE_ADDR, 0x0F, 0x00, 0x00, 0x00, 0x02, 0x01, 0x03}; /* both bits set */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x0F | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(0, coil_storage[0] & 0x03); /* neither bit 0 nor bit 1 set */
}

/* --- 0x10 Write Multiple Registers ---------------------------------------- */

static void test_fc10_write_multiple_registers_happy_path(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x10, 0x00, 0x00, 0x00, 0x02, 0x04, 0x00, 0x0A, 0x00, 0x14};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0x10, mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(0x00, mock.tx_buf[2]);
    TEST_ASSERT_EQUAL_INT(0x00, mock.tx_buf[3]);
    TEST_ASSERT_EQUAL_INT(0x00, mock.tx_buf[4]);
    TEST_ASSERT_EQUAL_INT(0x02, mock.tx_buf[5]);
    TEST_ASSERT_EQUAL_INT(10, holding_storage[0]);
    TEST_ASSERT_EQUAL_INT(20, holding_storage[1]);
}

static void test_fc10_write_multiple_registers_atomic_on_rejection(void)
{
    /* Second register value (10000) exceeds the validator's limit; the
     * first register's write must NOT be applied either. */
    uint8_t req[] = {SLAVE_ADDR, 0x10, 0x00, 0x00, 0x00, 0x02, 0x04, 0x00, 0x05, 0x27, 0x10};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x10 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
    TEST_ASSERT_EQUAL_INT(0, holding_storage[0]); /* unchanged despite being a valid value */
}

static void test_fc10_write_too_many_registers_is_illegal_value(void)
{
    /* qty (124) exceeds the protocol maximum of 123 registers per
     * request; the engine rejects this before it would even need to
     * look at (or physically receive, since 124 registers' worth of
     * data could not fit in a legal 256-byte RTU frame anyway) the
     * declared byte count/data, so a minimal header-only PDU suffices. */
    uint8_t req[] = {SLAVE_ADDR, 0x10, 0x00, 0x00, 0x00, 124, 248};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT((0x10 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fc01_read_coils_happy_path);
    RUN_TEST(test_fc01_read_coils_out_of_range_address);
    RUN_TEST(test_fc01_read_coils_zero_quantity_is_illegal_value);
    RUN_TEST(test_fc02_read_discrete_inputs_happy_path);
    RUN_TEST(test_fc03_read_holding_registers_happy_path);
    RUN_TEST(test_fc03_read_too_many_registers_is_illegal_value);
    RUN_TEST(test_fc04_read_input_registers_happy_path);
    RUN_TEST(test_fc05_write_single_coil_on_happy_path);
    RUN_TEST(test_fc05_write_single_coil_bad_value_is_illegal_value);
    RUN_TEST(test_fc05_write_single_coil_rejected_by_validator);
    RUN_TEST(test_fc06_write_single_register_happy_path_invokes_callbacks);
    RUN_TEST(test_fc06_write_single_register_rejected_by_validator);
    RUN_TEST(test_fc06_write_to_read_only_block_is_illegal_data_address);
    RUN_TEST(test_fc0f_write_multiple_coils_happy_path);
    RUN_TEST(test_fc0f_write_multiple_coils_bad_byte_count_is_illegal_value);
    RUN_TEST(test_fc0f_write_multiple_coils_partial_rejection_is_atomic);
    RUN_TEST(test_fc10_write_multiple_registers_happy_path);
    RUN_TEST(test_fc10_write_multiple_registers_atomic_on_rejection);
    RUN_TEST(test_fc10_write_too_many_registers_is_illegal_value);
    return UNITY_END();
}
