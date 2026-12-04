/**
 * @file test_framing.c
 * @brief Frame reception / validation edge cases: broadcast handling,
 * address mismatch, CRC errors, and malformed/truncated frames.
 */
#include "unity.h"
#include "test_helpers.h"

#define SLAVE_ADDR 0x11U

static uint16_t holding_storage[4];
static modbus_register_block_t holding_blocks[] = {
    {100U, 4U, holding_storage, 0U, NULL, NULL, NULL}
};

static modbus_regmap_t regmap = {
    holding_blocks, 1U,
    NULL, 0U,
    NULL, 0U,
    NULL, 0U
};

static modbus_slave_t inst;
static mock_transport_state_t mock;

static void setup(void)
{
    modbus_slave_config_t cfg;

    (void)memset(holding_storage, 0, sizeof(holding_storage));
    mock_transport_reset(&mock);

    cfg.slave_address = SLAVE_ADDR;
    cfg.regmap = &regmap;
    cfg.transport = mock_transport_make(&mock);
    cfg.baud_rate = 19200U;
    cfg.bits_per_char = 11U;

    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_OK, modbus_slave_init(&inst, &cfg));
}

static void test_valid_unicast_request_gets_a_response(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x03, 0x00, 0x64, 0x00, 0x02}; /* read 2 @ 100 */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(SLAVE_ADDR, mock.tx_buf[0]);
    TEST_ASSERT_EQUAL_INT(0x03, mock.tx_buf[1]);
}

static void test_broadcast_request_gets_no_response_but_is_applied(void)
{
    uint8_t req[] = {0x00, 0x06, 0x00, 0x64, 0x00, 0x2A}; /* broadcast write single reg */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0, mock.tx_call_count); /* no reply sent */
    TEST_ASSERT_EQUAL_INT(0x2A, holding_storage[0]); /* but write was applied */
    TEST_ASSERT_EQUAL_INT(1U, inst.stat_frames_ok);
}

static void test_address_mismatch_is_silently_ignored(void)
{
    uint8_t req[] = {0x22, 0x03, 0x00, 0x64, 0x00, 0x02}; /* some other slave address */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(0, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(1U, inst.stat_address_mismatch);
}

static void test_bad_crc_is_silently_ignored(void)
{
    uint8_t raw[] = {SLAVE_ADDR, 0x03, 0x00, 0x64, 0x00, 0x02, 0xAA, 0xAA}; /* bogus CRC */

    setup();
    feed_frame_bytes_raw(&inst, &mock, raw, sizeof(raw));

    TEST_ASSERT_EQUAL_INT(0, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(1U, inst.stat_crc_errors);
}

static void test_too_short_frame_is_silently_ignored(void)
{
    /* 3 bytes total can never contain addr+func+2 CRC bytes. */
    uint8_t raw[] = {SLAVE_ADDR, 0x03, 0x00};

    setup();
    feed_frame_bytes_raw(&inst, &mock, raw, sizeof(raw));

    TEST_ASSERT_EQUAL_INT(0, mock.tx_call_count);
}

static void test_truncated_pdu_gets_illegal_data_value_exception(void)
{
    /* Valid address/function/CRC framing, but the "read holding
     * registers" PDU is missing its quantity field. */
    uint8_t req[] = {SLAVE_ADDR, 0x03, 0x00, 0x64}; /* missing qty(2) */

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT((0x03 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, mock.tx_buf[2]);
}

static void test_unknown_function_code_gets_illegal_function_exception(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x55, 0x00, 0x00};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT((0x55 | 0x80), mock.tx_buf[1]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_FUNCTION, mock.tx_buf[2]);
}

static void test_bytes_trickling_in_with_short_gaps_form_one_frame(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x03, 0x00, 0x64, 0x00, 0x02};
    uint8_t frame[8];
    uint16_t crc;
    size_t i;

    setup();

    (void)memcpy(frame, req, sizeof(req));
    crc = modbus_crc16(frame, sizeof(req));
    frame[sizeof(req)] = (uint8_t)(crc & 0xFFU);
    frame[sizeof(req) + 1U] = (uint8_t)(crc >> 8);

    for (i = 0U; i < sizeof(frame); i++)
    {
        modbus_slave_on_byte_received(&inst, frame[i]);
        /* Gap smaller than the inter-frame silence threshold: polling now
         * must NOT prematurely process a partial frame. */
        mock_transport_advance_us(&mock, inst.t3_5_us / 4U);
        modbus_slave_poll(&inst);
        TEST_ASSERT_EQUAL_INT(0, mock.tx_call_count);
    }

    /* Now let real silence elapse and confirm the full frame is handled. */
    mock_transport_advance_us(&mock, inst.t3_5_us + 100U);
    modbus_slave_poll(&inst);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
}

static void test_oversized_frame_is_discarded(void)
{
    uint8_t raw[MODBUS_RTU_MAX_ADU_SIZE + 10];
    size_t i;

    setup();
    for (i = 0U; i < sizeof(raw); i++)
    {
        raw[i] = (uint8_t)(i & 0xFFU);
    }
    raw[0] = SLAVE_ADDR;

    feed_frame_bytes_raw(&inst, &mock, raw, sizeof(raw));

    TEST_ASSERT_EQUAL_INT(0, mock.tx_call_count);
}

static void test_state_returns_to_idle_after_processing(void)
{
    uint8_t req[] = {SLAVE_ADDR, 0x03, 0x00, 0x64, 0x00, 0x02};

    setup();
    feed_frame_bytes(&inst, &mock, req, sizeof(req));

    TEST_ASSERT_EQUAL_INT(MODBUS_STATE_IDLE, modbus_slave_get_state(&inst));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_valid_unicast_request_gets_a_response);
    RUN_TEST(test_broadcast_request_gets_no_response_but_is_applied);
    RUN_TEST(test_address_mismatch_is_silently_ignored);
    RUN_TEST(test_bad_crc_is_silently_ignored);
    RUN_TEST(test_too_short_frame_is_silently_ignored);
    RUN_TEST(test_truncated_pdu_gets_illegal_data_value_exception);
    RUN_TEST(test_unknown_function_code_gets_illegal_function_exception);
    RUN_TEST(test_bytes_trickling_in_with_short_gaps_form_one_frame);
    RUN_TEST(test_oversized_frame_is_discarded);
    RUN_TEST(test_state_returns_to_idle_after_processing);
    return UNITY_END();
}
