/**
 * @file test_function_codes.c
 * @brief Happy-path and exception-path tests for every supported Modbus
 * function code (0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0F, 0x10, 0x16, 0x17).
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

/* --- 0x16 Mask Write Register ---------------------------------------------- */

static void expect_exception(uint8_t function_code, modbus_exception_code_t code)
{
    TEST_ASSERT_EQUAL_INT(5, mock.tx_len);
    TEST_ASSERT_EQUAL_INT((function_code | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(code, mock.tx_buf[2]);
}

static void test_fc16_example_of_the_specification(void)
{
    /* Register 4 holds 0x12. AND 0xF2, OR 0x25 must give 0x17. */
    uint8_t req[] = {SLAVE_ADDR, 0x16, 0x00, 0x04, 0x00, 0xF2, 0x00, 0x25};

    setup();
    holding_storage[4] = 0x0012U;
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(sizeof(req) + 2U, mock.tx_len);
    TEST_ASSERT_EQUAL_MEMORY(req, mock.tx_buf, sizeof(req)); /* echoes request */
    TEST_ASSERT_EQUAL_INT(0x0017, holding_storage[4]);
    TEST_ASSERT_EQUAL_INT(1, change_calls);
    TEST_ASSERT_EQUAL_INT(4, last_changed_address);
    TEST_ASSERT_EQUAL_INT(0x0012, last_old_value);
    TEST_ASSERT_EQUAL_INT(0x0017, last_new_value);
}

static void test_fc16_validator_sees_the_result_and_not_the_masks(void)
{
    /* Both masks are far above the limit of 1000, the result 0x0103 is not. */
    uint8_t good[] = {SLAVE_ADDR, 0x16, 0x00, 0x02, 0xFF, 0xF0, 0xFF, 0x03};
    /* Setting bit 15 gives a result above the limit. */
    uint8_t bad[] = {SLAVE_ADDR, 0x16, 0x00, 0x02, 0x7F, 0xFF, 0x80, 0x00};

    setup();
    holding_storage[2] = 0x0100U;
    feed_frame_bytes(&inst, &mock, good, sizeof(good));
    TEST_ASSERT_EQUAL_MEMORY(good, mock.tx_buf, sizeof(good));
    TEST_ASSERT_EQUAL_INT(0x0103, holding_storage[2]);

    feed_frame_bytes(&inst, &mock, bad, sizeof(bad));
    expect_exception(0x16U, MODBUS_EXC_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL_INT(0x0103, holding_storage[2]); /* unchanged */
}

static void test_fc16_read_only_or_unmapped_is_illegal_data_address(void)
{
    uint8_t read_only[] = {SLAVE_ADDR, 0x16, 0x00, 0x64, 0x00, 0x00, 0x00, 0x01};
    uint8_t unmapped[] = {SLAVE_ADDR, 0x16, 0x00, 0x0A, 0x00, 0x00, 0x00, 0x01};

    setup();
    feed_frame_bytes(&inst, &mock, read_only, sizeof(read_only));
    expect_exception(0x16U, MODBUS_EXC_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL_INT(0, readonly_storage[0]);

    setup();
    feed_frame_bytes(&inst, &mock, unmapped, sizeof(unmapped));
    expect_exception(0x16U, MODBUS_EXC_ILLEGAL_DATA_ADDRESS);
}

static void test_fc16_wrong_length_is_illegal_value(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x16, 0x00, 0x04, 0x00, 0x00, 0x00, 0x25, 0x00};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req) - 2U);
    expect_exception(0x16U, MODBUS_EXC_ILLEGAL_DATA_VALUE);

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));
    expect_exception(0x16U, MODBUS_EXC_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL_INT(0, holding_storage[4]);
}

static void test_fc16_broadcast_is_applied_without_an_answer(void)
{
    uint8_t req[] = {MODBUS_BROADCAST_ADDRESS, 0x16, 0x00, 0x04, 0x00, 0xF2, 0x00, 0x25};

    setup();
    holding_storage[4] = 0x0012U;
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(0x0017, holding_storage[4]);
}

/* --- 0x17 Read/Write Multiple Registers ------------------------------------- */

static void test_fc17_writes_before_it_reads(void)
{
    /* Read registers 1..4, write registers 2..3: the answer holds the new values. */
    uint8_t req[] = {SLAVE_ADDR, 0x17, 0x00, 0x01, 0x00, 0x04, 0x00, 0x02, 0x00, 0x02, 0x04,
                     0x01, 0x02, 0x03, 0x03};
    const uint8_t resp[] = {SLAVE_ADDR, 0x17, 0x08, 0x00, 0x0B, 0x01, 0x02, 0x03, 0x03, 0x00, 0x0E};

    setup();
    holding_storage[1] = 11U;
    holding_storage[2] = 12U;
    holding_storage[3] = 13U;
    holding_storage[4] = 14U;
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(sizeof(resp) + 2U, mock.tx_len);
    TEST_ASSERT_EQUAL_MEMORY(resp, mock.tx_buf, sizeof(resp));
    TEST_ASSERT_EQUAL_INT(0x0102, holding_storage[2]);
    TEST_ASSERT_EQUAL_INT(0x0303, holding_storage[3]);
    TEST_ASSERT_EQUAL_INT(2, change_calls);
}

static void test_fc17_reads_a_read_only_block(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x17, 0x00, 0x64, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x02, 0x00, 0x07};
    const uint8_t resp[] = {SLAVE_ADDR, 0x17, 0x04, 0xAB, 0xCD, 0x12, 0x34};

    setup();
    readonly_storage[0] = 0xABCDU;
    readonly_storage[1] = 0x1234U;
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_MEMORY(resp, mock.tx_buf, sizeof(resp));
    TEST_ASSERT_EQUAL_INT(7, holding_storage[0]);
}

static void test_fc17_bad_read_range_writes_nothing(void)
{
    /* Registers 9..10: the second one is not mapped. The write part is valid. */
    uint8_t req[] = {SLAVE_ADDR, 0x17, 0x00, 0x09, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x02, 0x00, 0x07};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    expect_exception(0x17U, MODBUS_EXC_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL_INT(0, holding_storage[0]);
    TEST_ASSERT_EQUAL_INT(0, change_calls);
}

static void test_fc17_rejected_write_is_atomic(void)
{
    /* The second value, 10000, is above the limit of the validator. */
    uint8_t value[] = {SLAVE_ADDR, 0x17, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x04,
                       0x00, 0x05, 0x27, 0x10};
    uint8_t read_only[] = {SLAVE_ADDR, 0x17, 0x00, 0x00, 0x00, 0x01, 0x00, 0x64, 0x00, 0x01, 0x02, 0x00, 0x05};

    setup();
    feed_frame_bytes(&inst, &mock, value, sizeof(value));
    expect_exception(0x17U, MODBUS_EXC_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL_INT(0, holding_storage[0]);
    TEST_ASSERT_EQUAL_INT(0, change_calls);

    setup();
    feed_frame_bytes(&inst, &mock, read_only, sizeof(read_only));
    expect_exception(0x17U, MODBUS_EXC_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL_INT(0, readonly_storage[0]);
}

static void test_fc17_bad_quantity_or_length_is_illegal_value(void)
{
    /* Each row differs from a valid request in one place. */
    static const struct
    {
        uint8_t read_qty;
        uint8_t write_qty;
        uint8_t byte_count;
        size_t data_len;
    } bad[] = {
        {0U, 1U, 2U, 2U},     {126U, 1U, 2U, 2U}, /* read 1 to 125 */
        {1U, 0U, 0U, 0U},     {1U, 122U, 244U, 0U}, /* write 1 to 121 */
        {1U, 1U, 1U, 2U},     {1U, 1U, 4U, 4U},   /* byte count is not 2 * quantity */
        {1U, 1U, 2U, 1U},     {1U, 1U, 2U, 3U},   /* less and more data than announced */
    };
    size_t i;

    for (i = 0U; i < (sizeof(bad) / sizeof(bad[0])); i++)
    {
        uint8_t req[16] = {SLAVE_ADDR, 0x17};

        req[5] = bad[i].read_qty;
        req[9] = bad[i].write_qty;
        req[10] = bad[i].byte_count;
        req[12] = 7U;
        setup();
        feed_frame_bytes(&inst, &mock, req, 11U + bad[i].data_len);
        expect_exception(0x17U, MODBUS_EXC_ILLEGAL_DATA_VALUE);
        TEST_ASSERT_EQUAL_INT(0, holding_storage[0]);
    }

    {
        uint8_t no_byte_count[] = {SLAVE_ADDR, 0x17, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01};

        setup();
        feed_frame_bytes(&inst, &mock, no_byte_count, sizeof(no_byte_count));
        expect_exception(0x17U, MODBUS_EXC_ILLEGAL_DATA_VALUE);
    }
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
    RUN_TEST(test_fc16_example_of_the_specification);
    RUN_TEST(test_fc16_validator_sees_the_result_and_not_the_masks);
    RUN_TEST(test_fc16_read_only_or_unmapped_is_illegal_data_address);
    RUN_TEST(test_fc16_wrong_length_is_illegal_value);
    RUN_TEST(test_fc16_broadcast_is_applied_without_an_answer);
    RUN_TEST(test_fc17_writes_before_it_reads);
    RUN_TEST(test_fc17_reads_a_read_only_block);
    RUN_TEST(test_fc17_bad_read_range_writes_nothing);
    RUN_TEST(test_fc17_rejected_write_is_atomic);
    RUN_TEST(test_fc17_bad_quantity_or_length_is_illegal_value);
    return UNITY_END();
}
