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

/* --- A receive interrupt landing inside modbus_slave_poll() --------- */

static const uint8_t *interrupt_bytes;
static size_t interrupt_byte_count;

static void receive_interrupt(void)
{
    size_t i;

    for (i = 0U; i < interrupt_byte_count; i++)
    {
        mock_transport_advance_us(&mock, 20U);
        modbus_slave_on_byte_received(&inst, interrupt_bytes[i]);
    }
}

/* Read 1 register at 100, with its CRC. */
static void make_read_request(uint8_t frame[8])
{
    static const uint8_t req[] = {SLAVE_ADDR, 0x03, 0x00, 0x64, 0x00, 0x01};
    uint16_t crc = modbus_crc16(req, sizeof(req));

    (void)memcpy(frame, req, sizeof(req));
    frame[6] = (uint8_t)(crc & 0xFFU);
    frame[7] = (uint8_t)(crc >> 8);
}

/* Deliver byte 5 of a frame from an interrupt just after poll() read the
 * clock, "gap" microseconds after byte 4. The frame must still complete. */
static void check_byte_during_time_read(uint32_t gap)
{
    uint8_t frame[8];
    size_t i;

    setup();
    make_read_request(frame);
    for (i = 0U; i < 4U; i++)
    {
        modbus_slave_on_byte_received(&inst, frame[i]);
    }
    mock_transport_advance_us(&mock, gap);

    interrupt_bytes = &frame[4];
    interrupt_byte_count = 1U;
    mock.interrupt_after_time_read = receive_interrupt;
    modbus_slave_poll(&inst);

    TEST_ASSERT_EQUAL_INT(MODBUS_STATE_RECEIVING, modbus_slave_get_state(&inst));
    TEST_ASSERT_EQUAL_INT(0U, inst.stat_frames_received);

    for (i = 5U; i < sizeof(frame); i++)
    {
        modbus_slave_on_byte_received(&inst, frame[i]);
    }
    mock_transport_advance_us(&mock, inst.t3_5_us + 100U);
    modbus_slave_poll(&inst);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(1U, inst.stat_frames_ok);
}

static void test_byte_during_time_read_does_not_end_the_frame(void)
{
    check_byte_during_time_read(500U);
}

static void test_byte_just_as_silence_expires_does_not_end_the_frame(void)
{
    setup(); /* computes t3_5_us */
    check_byte_during_time_read(inst.t3_5_us);
}

static void test_bytes_during_transmit_are_ignored(void)
{
    static const uint8_t echo[] = {SLAVE_ADDR, 0x03, 0x02, 0x00, 0x00};
    uint8_t frame[8];

    setup();
    make_read_request(frame);
    interrupt_bytes = echo;
    interrupt_byte_count = sizeof(echo);
    mock.interrupt_during_transmit = receive_interrupt;
    feed_frame_bytes_raw(&inst, &mock, frame, sizeof(frame));
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(MODBUS_STATE_IDLE, modbus_slave_get_state(&inst));

    /* The next request starts clean. */
    feed_frame_bytes_raw(&inst, &mock, frame, sizeof(frame));
    TEST_ASSERT_EQUAL_INT(2, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(2U, inst.stat_frames_ok);
}

static int noise_during_validate(void *user_ctx, uint16_t address, uint16_t new_value)
{
    (void)user_ctx;
    (void)address;
    (void)new_value;
    receive_interrupt();
    return 0; /* accept the write */
}

static void test_bytes_during_processing_do_not_change_the_request(void)
{
    static const uint8_t noise[] = {0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD};
    uint8_t req[] = {SLAVE_ADDR, 0x06, 0x00, 0x64, 0x12, 0x34};

    setup();
    holding_blocks[0].validate = noise_during_validate;
    interrupt_bytes = noise;
    interrupt_byte_count = sizeof(noise);
    feed_frame_bytes(&inst, &mock, req, sizeof(req));
    holding_blocks[0].validate = NULL;

    TEST_ASSERT_EQUAL_INT(0x1234, holding_storage[0]);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(0, memcmp(mock.tx_buf, req, sizeof(req))); /* echoes the request */
}

static void test_init_refuses_an_incomplete_configuration(void)
{
    modbus_slave_config_t good;
    modbus_slave_config_t bad;

    setup();
    good = inst.config;

    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_ERR_INVALID_ARG, modbus_slave_init(NULL, &good));
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_ERR_INVALID_ARG, modbus_slave_init(&inst, NULL));
    bad = good;
    bad.regmap = NULL;
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_ERR_INVALID_ARG, modbus_slave_init(&inst, &bad));
    bad = good;
    bad.transport.transmit = NULL;
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_ERR_INVALID_ARG, modbus_slave_init(&inst, &bad));
    bad = good;
    bad.slave_address = 0U;
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_ERR_INVALID_ARG, modbus_slave_init(&inst, &bad));
    bad.slave_address = 248U;
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_ERR_INVALID_ARG, modbus_slave_init(&inst, &bad));
    bad = good;
    bad.baud_rate = 0U;
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_ERR_INVALID_ARG, modbus_slave_init(&inst, &bad));
    bad = good;
    bad.bits_per_char = 0U;
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_ERR_INVALID_ARG, modbus_slave_init(&inst, &bad));
}

static void test_timing_is_fixed_above_19200_baud(void)
{
    modbus_slave_config_t cfg;

    setup();
    cfg = inst.config;
    cfg.baud_rate = 115200U;
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_OK, modbus_slave_init(&inst, &cfg));
    TEST_ASSERT_EQUAL_INT(750U, inst.t1_5_us);
    TEST_ASSERT_EQUAL_INT(1750U, inst.t3_5_us);
}

/* --- The 1.5-character gap ------------------------------------------ */

/* Send a read request with "silence" extra microseconds before byte 5. */
static void send_with_gap(uint32_t silence)
{
    uint8_t frame[8];
    size_t i;

    make_read_request(frame);
    for (i = 0U; i < sizeof(frame); i++)
    {
        mock_transport_advance_us(&mock, inst.char_time_us + ((i == 4U) ? silence : 0U));
        modbus_slave_on_byte_received(&inst, frame[i]);
    }
    mock_transport_advance_us(&mock, inst.t3_5_us);
    modbus_slave_poll(&inst);
}

static void test_strict_gap_accepts_the_limit_and_rejects_more(void)
{
    setup();
    modbus_slave_set_strict_gap(&inst, 1);

    send_with_gap(inst.t1_5_us);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(0U, inst.stat_gap_errors);

    send_with_gap(inst.t1_5_us + 1U);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(1U, inst.stat_gap_errors);

    send_with_gap(0U); /* the next frame starts clean */
    TEST_ASSERT_EQUAL_INT(2, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(1U, inst.stat_gap_errors);
}

static void test_strict_gap_survives_a_clock_wraparound(void)
{
    setup();
    modbus_slave_set_strict_gap(&inst, 1);
    mock_transport_advance_us(&mock, 0U - (inst.char_time_us * 4U)); /* wraps inside the frame */
    send_with_gap(0U);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
}

static void test_a_gap_is_accepted_by_default(void)
{
    setup();
    send_with_gap(inst.t1_5_us + 1U);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
}

/* --- poll() held up while the bus goes on --------------------------- */

/* A whole frame at line speed, after "silence" and without any poll(). */
static void send_unpolled(const uint8_t *frame, size_t len, uint32_t silence)
{
    size_t i;

    mock_transport_advance_us(&mock, silence);
    for (i = 0U; i < len; i++)
    {
        mock_transport_advance_us(&mock, inst.char_time_us);
        modbus_slave_on_byte_received(&inst, frame[i]);
    }
}

static void check_late_poll(int strict)
{
    /* Another slave's answer, then a request to this one. */
    static const uint8_t other[] = {0x05, 0x06, 0x00, 0x01, 0x12, 0x34, 0xD4, 0xF9};
    uint8_t frame[8];

    setup();
    modbus_slave_set_strict_gap(&inst, strict);
    TEST_ASSERT_EQUAL_INT(0U, modbus_crc16(other, sizeof(other)));
    make_read_request(frame);
    send_unpolled(other, sizeof(other), 0U);
    send_unpolled(frame, sizeof(frame), inst.t3_5_us);
    mock_transport_advance_us(&mock, inst.t3_5_us);
    modbus_slave_poll(&inst);

    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(1U, inst.stat_frames_ok);
    TEST_ASSERT_EQUAL_INT(1U, inst.stat_frames_missed);
    TEST_ASSERT_EQUAL_INT(0U, inst.stat_crc_errors);
}

static void test_a_late_poll_answers_the_newest_request(void)
{
    check_late_poll(0);
    check_late_poll(1);
}

static void test_a_late_poll_recovers_after_noise(void)
{
    uint8_t noise[MODBUS_RTU_MAX_ADU_SIZE + 1U];
    uint8_t frame[8];

    setup();
    (void)memset(noise, 0x55, sizeof(noise));
    make_read_request(frame);
    send_unpolled(noise, sizeof(noise), 0U);
    send_unpolled(frame, sizeof(frame), inst.t3_5_us);
    mock_transport_advance_us(&mock, inst.t3_5_us);
    modbus_slave_poll(&inst);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
}

static void test_a_frame_delivered_in_pieces_is_one_frame(void)
{
    uint8_t frame[8];

    setup();
    make_read_request(frame);
    send_unpolled(frame, 5U, 0U);
    send_unpolled(&frame[5], 3U, inst.t3_5_us * 2U);
    mock_transport_advance_us(&mock, inst.t3_5_us);
    modbus_slave_poll(&inst);
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
    TEST_ASSERT_EQUAL_INT(0U, inst.stat_frames_missed);
}

static void test_init_accepts_the_slaves_own_configuration(void)
{
    uint8_t frame[8];

    setup();
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_OK, modbus_slave_init(&inst, &inst.config));
    TEST_ASSERT_EQUAL_INT(SLAVE_ADDR, inst.config.slave_address);
    TEST_ASSERT_TRUE(inst.config.transport.transmit != NULL);
    make_read_request(frame);
    feed_frame_bytes_raw(&inst, &mock, frame, sizeof(frame));
    TEST_ASSERT_EQUAL_INT(1, mock.tx_call_count);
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
    RUN_TEST(test_byte_during_time_read_does_not_end_the_frame);
    RUN_TEST(test_byte_just_as_silence_expires_does_not_end_the_frame);
    RUN_TEST(test_bytes_during_transmit_are_ignored);
    RUN_TEST(test_bytes_during_processing_do_not_change_the_request);
    RUN_TEST(test_init_refuses_an_incomplete_configuration);
    RUN_TEST(test_timing_is_fixed_above_19200_baud);
    RUN_TEST(test_strict_gap_accepts_the_limit_and_rejects_more);
    RUN_TEST(test_strict_gap_survives_a_clock_wraparound);
    RUN_TEST(test_a_gap_is_accepted_by_default);
    RUN_TEST(test_a_late_poll_answers_the_newest_request);
    RUN_TEST(test_a_late_poll_recovers_after_noise);
    RUN_TEST(test_a_frame_delivered_in_pieces_is_one_frame);
    RUN_TEST(test_init_accepts_the_slaves_own_configuration);
    return UNITY_END();
}
