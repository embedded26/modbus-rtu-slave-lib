/**
 * @file test_tcp.c
 * @brief Modbus TCP: finding requests in the byte stream, the header of the
 * response, and when a connection must be closed.
 */
#include "unity.h"
#include "test_helpers.h"
#include "modbus_tcp.h"

static uint16_t holding[125];
static modbus_register_block_t holding_blocks[] = {{0U, 125U, holding, 0U, NULL, NULL, NULL}};
static const modbus_regmap_t regmap = {holding_blocks, 1U, NULL, 0U, NULL, 0U, NULL, 0U};

/* What the client has received. */
static uint8_t sent[1024];
static size_t sent_len;
static int send_calls;
static int send_result;

static int record_send(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    send_calls++;
    if ((send_result == 0) && (len <= (sizeof(sent) - sent_len)))
    {
        (void)memcpy(&sent[sent_len], data, len);
        sent_len += len;
    }
    return send_result;
}

static const modbus_tcp_config_t config = {&regmap, record_send, NULL};
static modbus_tcp_conn_t conn;

static void setup(void)
{
    (void)memset(holding, 0, sizeof(holding));
    holding[0] = 0x1234U;
    holding[1] = 0x5678U;
    sent_len = 0U;
    send_calls = 0;
    send_result = 0;
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_init(&conn, &config));
}

/* Read two holding registers at 0, transaction 0xABCD, unit 0xFF. */
static const uint8_t read_req[] = {0xAB, 0xCD, 0, 0, 0, 6, 0xFF, 0x03, 0, 0, 0, 2};
static const uint8_t read_resp[] = {0xAB, 0xCD, 0, 0, 0, 7, 0xFF, 0x03, 4, 0x12, 0x34, 0x56, 0x78};

static void test_response_repeats_transaction_and_unit(void)
{
    setup();
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, read_req, sizeof(read_req)));
    TEST_ASSERT_EQUAL_INT(sizeof(read_resp), sent_len);
    TEST_ASSERT_EQUAL_MEMORY(read_resp, sent, sizeof(read_resp));
    TEST_ASSERT_EQUAL_INT(1, conn.stat_frames_ok);
}

static void test_every_unit_identifier_is_answered(void)
{
    unsigned unit;

    for (unit = 0U; unit < 256U; unit++)
    {
        uint8_t req[sizeof(read_req)];

        setup();
        (void)memcpy(req, read_req, sizeof(req));
        req[6] = (uint8_t)unit;
        TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, req, sizeof(req)));
        TEST_ASSERT_EQUAL_INT(sizeof(read_resp), sent_len);
        TEST_ASSERT_EQUAL_INT(unit, sent[6]);
    }
}

static void test_request_split_at_every_position(void)
{
    size_t cut;

    for (cut = 0U; cut <= sizeof(read_req); cut++)
    {
        setup();
        TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, read_req, cut));
        TEST_ASSERT_EQUAL_INT((cut == sizeof(read_req)) ? 1 : 0, send_calls);
        TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, &read_req[cut], sizeof(read_req) - cut));
        TEST_ASSERT_EQUAL_INT(1, send_calls);
        TEST_ASSERT_EQUAL_MEMORY(read_resp, sent, sizeof(read_resp));
    }
}

static void test_several_requests_at_once_are_answered_in_order(void)
{
    uint8_t stream[(3U * sizeof(read_req)) + 5U];
    size_t i;

    setup();
    for (i = 0U; i < 3U; i++)
    {
        (void)memcpy(&stream[i * sizeof(read_req)], read_req, sizeof(read_req));
        stream[(i * sizeof(read_req)) + 1U] = (uint8_t)i;
    }
    (void)memcpy(&stream[3U * sizeof(read_req)], read_req, 5U); /* the start of a fourth */

    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, stream, sizeof(stream)));
    TEST_ASSERT_EQUAL_INT(3, send_calls);
    for (i = 0U; i < 3U; i++)
    {
        TEST_ASSERT_EQUAL_INT(i, sent[(i * sizeof(read_resp)) + 1U]);
    }
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, &read_req[5], sizeof(read_req) - 5U));
    TEST_ASSERT_EQUAL_INT(4, send_calls);
    TEST_ASSERT_EQUAL_MEMORY(read_resp, &sent[3U * sizeof(read_resp)], sizeof(read_resp));
}

static void test_exception_response(void)
{
    const uint8_t req[] = {0, 1, 0, 0, 0, 6, 1, 0x03, 0x03, 0xE8, 0, 1}; /* register 1000 */
    const uint8_t resp[] = {0, 1, 0, 0, 0, 3, 1, 0x83, 2};

    setup();
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, req, sizeof(req)));
    TEST_ASSERT_EQUAL_INT(sizeof(resp), sent_len);
    TEST_ASSERT_EQUAL_MEMORY(resp, sent, sizeof(resp));
    TEST_ASSERT_EQUAL_INT(1, conn.stat_exceptions_sent);
}

static void test_shortest_message_is_answered(void)
{
    const uint8_t req[] = {0, 1, 0, 0, 0, 2, 1, 0x2B}; /* a function code and nothing else */
    const uint8_t resp[] = {0, 1, 0, 0, 0, 3, 1, 0xAB, 1};

    setup();
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, req, sizeof(req)));
    TEST_ASSERT_EQUAL_INT(sizeof(resp), sent_len);
    TEST_ASSERT_EQUAL_MEMORY(resp, sent, sizeof(resp));
}

static void test_longest_response_and_longest_message(void)
{
    const uint8_t read_all[] = {0, 1, 0, 0, 0, 6, 1, 0x03, 0, 0, 0, 125};
    uint8_t longest[MODBUS_TCP_MAX_ADU_SIZE] = {0, 2, 0, 0, 0, 254, 1, 0x10, 0, 0, 0, 123, 246};

    setup();
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, read_all, sizeof(read_all)));
    TEST_ASSERT_EQUAL_INT(259, sent_len);
    TEST_ASSERT_EQUAL_INT(253, sent[5]);

    /* One byte more than 123 registers need, so the PDU is refused. */
    sent_len = 0U;
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, longest, sizeof(longest)));
    TEST_ASSERT_EQUAL_INT(9, sent_len);
    TEST_ASSERT_EQUAL_INT(0x90, sent[7]);
    TEST_ASSERT_EQUAL_INT(MODBUS_EXC_ILLEGAL_DATA_VALUE, sent[8]);
}

static void test_read_write_multiple_registers_at_its_limits(void)
{
    /* Read registers 0 to 124 and write registers 4 to 124, the most of each. */
    uint8_t req[7U + 10U + 242U] = {0, 3, 0, 0, 0, 253, 1, 0x17, 0, 0, 0, 125, 0, 4, 0, 121, 242};
    size_t i;

    setup();
    for (i = 0U; i < 242U; i++)
    {
        req[17U + i] = (uint8_t)(i + 1U);
    }
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, req, sizeof(req)));
    TEST_ASSERT_EQUAL_INT(259, sent_len);
    TEST_ASSERT_EQUAL_INT(253, sent[5]);
    TEST_ASSERT_EQUAL_INT(0x17, sent[7]);
    TEST_ASSERT_EQUAL_INT(250, sent[8]);
    TEST_ASSERT_EQUAL_MEMORY(&read_resp[9], &sent[9], 4U); /* registers 0 and 1, not written */
    TEST_ASSERT_EQUAL_MEMORY(&req[17], &sent[17], 242U);
    TEST_ASSERT_EQUAL_INT(0x0102, holding[4]);
    TEST_ASSERT_EQUAL_INT(0xF1F2, holding[124]);
}

static void test_other_protocol_is_skipped_without_an_answer(void)
{
    uint8_t other[] = {0, 1, 0, 1, 0, 6, 1, 0x06, 0, 0, 0, 99}; /* would write register 0 */

    setup();
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, other, sizeof(other)));
    other[2] = 1U;
    other[3] = 0U;
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, other, sizeof(other)));
    TEST_ASSERT_EQUAL_INT(0, send_calls);
    TEST_ASSERT_EQUAL_INT(0x1234, holding[0]);
    TEST_ASSERT_EQUAL_INT(2, conn.stat_frames_discarded);

    /* The stream is still in step. */
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, read_req, sizeof(read_req)));
    TEST_ASSERT_EQUAL_MEMORY(read_resp, sent, sizeof(read_resp));
}

static void test_impossible_length_closes_the_connection(void)
{
    static const unsigned lengths[] = {0U, 1U, 255U, 256U, 0xFFFFU};
    size_t i;

    for (i = 0U; i < (sizeof(lengths) / sizeof(lengths[0])); i++)
    {
        uint8_t stream[6U + sizeof(read_req)] = {0};

        setup();
        stream[4] = (uint8_t)(lengths[i] >> 8);
        stream[5] = (uint8_t)lengths[i];
        (void)memcpy(&stream[6], read_req, sizeof(read_req));

        TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, stream, 5U));
        TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_CLOSE, modbus_tcp_receive(&conn, &stream[5], sizeof(stream) - 5U));
        TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_CLOSE, modbus_tcp_receive(&conn, read_req, sizeof(read_req)));
        TEST_ASSERT_EQUAL_INT(0, send_calls);
    }
}

static void test_failed_send_closes_the_connection(void)
{
    uint8_t two[2U * sizeof(read_req)];

    setup();
    (void)memcpy(two, read_req, sizeof(read_req));
    (void)memcpy(&two[sizeof(read_req)], read_req, sizeof(read_req));
    send_result = -1;
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_CLOSE, modbus_tcp_receive(&conn, two, sizeof(two)));
    TEST_ASSERT_EQUAL_INT(1, send_calls); /* the second request is not executed */

    send_result = 0;
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_CLOSE, modbus_tcp_receive(&conn, read_req, sizeof(read_req)));
    TEST_ASSERT_EQUAL_INT(1, send_calls);
}

static void test_init_starts_a_used_connection_again(void)
{
    setup();
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, read_req, 9U)); /* left half done */
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_init(&conn, &conn.config));
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, read_req, sizeof(read_req)));
    TEST_ASSERT_EQUAL_MEMORY(read_resp, sent, sizeof(read_resp));
}

static void test_invalid_arguments(void)
{
    modbus_tcp_config_t bad = config;

    setup();
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_INVALID_ARG, modbus_tcp_init(NULL, &config));
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_INVALID_ARG, modbus_tcp_init(&conn, NULL));
    bad.regmap = NULL;
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_INVALID_ARG, modbus_tcp_init(&conn, &bad));
    bad = config;
    bad.send = NULL;
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_INVALID_ARG, modbus_tcp_init(&conn, &bad));
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_INVALID_ARG, modbus_tcp_receive(NULL, read_req, 1U));
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_ERR_INVALID_ARG, modbus_tcp_receive(&conn, NULL, 1U));
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, NULL, 0U));
}

static void test_rtu_and_tcp_share_one_map(void)
{
    static modbus_slave_t rtu;
    static mock_transport_state_t mock;
    const uint8_t rtu_write[] = {0x11, 0x06, 0, 1, 0xBE, 0xEF};
    modbus_slave_config_t cfg;

    setup();
    mock_transport_reset(&mock);
    cfg.slave_address = 0x11U;
    cfg.regmap = &regmap;
    cfg.transport = mock_transport_make(&mock);
    cfg.baud_rate = 19200U;
    cfg.bits_per_char = 11U;
    TEST_ASSERT_EQUAL_INT(MODBUS_SLAVE_OK, modbus_slave_init(&rtu, &cfg));

    feed_frame_bytes(&rtu, &mock, rtu_write, sizeof(rtu_write));
    TEST_ASSERT_EQUAL_INT(MODBUS_TCP_OK, modbus_tcp_receive(&conn, read_req, sizeof(read_req)));
    TEST_ASSERT_EQUAL_INT(0xBE, sent[11]);
    TEST_ASSERT_EQUAL_INT(0xEF, sent[12]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_response_repeats_transaction_and_unit);
    RUN_TEST(test_every_unit_identifier_is_answered);
    RUN_TEST(test_request_split_at_every_position);
    RUN_TEST(test_several_requests_at_once_are_answered_in_order);
    RUN_TEST(test_exception_response);
    RUN_TEST(test_shortest_message_is_answered);
    RUN_TEST(test_longest_response_and_longest_message);
    RUN_TEST(test_read_write_multiple_registers_at_its_limits);
    RUN_TEST(test_other_protocol_is_skipped_without_an_answer);
    RUN_TEST(test_impossible_length_closes_the_connection);
    RUN_TEST(test_failed_send_closes_the_connection);
    RUN_TEST(test_init_starts_a_used_connection_again);
    RUN_TEST(test_invalid_arguments);
    RUN_TEST(test_rtu_and_tcp_share_one_map);
    return UNITY_END();
}
