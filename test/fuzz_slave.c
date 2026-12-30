/**
 * @file fuzz_slave.c
 * @brief Random-input test: feeds arbitrary frames to the engine and checks
 * the properties that must hold for every input.
 *
 * With -DFUZZ_LIBFUZZER it is a libFuzzer target (clang -fsanitize=fuzzer).
 * Otherwise it brings its own main() with a seeded generator, so that the
 * same checks run in the normal test suite: fuzz_slave [frames] [seed].
 *
 * Input format: any number of [mode][length][bytes...] records.
 *
 * Mode bit 3 clear: an RTU frame. Bit 0 appends a valid CRC, bit 1 replaces
 * the address by the slave's own, and bit 2 replaces it by the broadcast
 * address.
 *
 * Mode bit 3 set: bytes of one TCP connection, delivered in pieces whose size
 * comes from bits 4 to 7. Bit 0 puts a valid header in front, so that the
 * record is one request: unit identifier and PDU.
 */
#include "mock_transport.h"
#include "modbus_crc.h"
#include "modbus_slave.h"
#include "modbus_tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLAVE_ADDR 0x11U
#define CANARY 0xA5C3U

#define CHECK(cond)                                                           \
    do                                                                        \
    {                                                                         \
        if (!(cond))                                                          \
        {                                                                     \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            abort();                                                          \
        }                                                                     \
    } while (0)

/* The engine's storage. Guard words around each area show an out-of-bounds
 * write even without a sanitizer. */
static struct
{
    uint16_t guard0;
    uint16_t low[10];
    uint16_t guard1;
    uint16_t limited[130];
    uint16_t guard2;
    uint16_t fixed[5];
    uint16_t guard3;
    uint16_t top[6];
    uint16_t guard4;
    uint16_t input[5];
    uint16_t guard5;
    uint8_t coils[32];
    uint16_t guard6;
    uint8_t top_coils[1];
    uint8_t discrete[2];
    uint16_t guard7;
} mem;

static int below_1000(void *ctx, uint16_t address, uint16_t value)
{
    (void)ctx;
    (void)address;
    return (value < 1000U) ? 0 : 1; /* 0 accepts */
}

/* "low" and "limited" touch, so one request can span both. "top" ends at the
 * last address, where start + count no longer fits in 16 bits. */
static const modbus_register_block_t holding_blocks[] = {
    {0U, 10U, mem.low, 0U, NULL, NULL, NULL},
    {10U, 130U, mem.limited, 0U, below_1000, NULL, NULL},
    {200U, 5U, mem.fixed, 1U, NULL, NULL, NULL},
    {65530U, 6U, mem.top, 0U, NULL, NULL, NULL}};
static const modbus_register_block_t input_blocks[] = {
    {0U, 5U, mem.input, 1U, NULL, NULL, NULL}};
static const modbus_coil_block_t coil_blocks[] = {
    {0U, 256U, mem.coils, 0U, NULL, NULL, NULL},
    {65528U, 8U, mem.top_coils, 0U, NULL, NULL, NULL}};
static const modbus_coil_block_t discrete_blocks[] = {
    {0U, 12U, mem.discrete, 1U, NULL, NULL, NULL}};
static const modbus_regmap_t regmap = {
    holding_blocks, 4U, input_blocks, 1U, coil_blocks, 2U, discrete_blocks, 1U};

/* The model: what each address must hold. Written from the Modbus
 * specification and the map above, without using the library's code. */
static uint16_t model_regs[65536];
static uint8_t model_coils[65536];

static int reg_mapped(uint32_t a) { return (a < 140U) || ((a >= 200U) && (a < 205U)) || ((a >= 65530U) && (a <= 65535U)); }
static int coil_mapped(uint32_t a) { return (a < 256U) || (a >= 65528U); }
static uint16_t input_value(uint32_t a) { return (uint16_t)(0x1100U + a); }
static uint8_t discrete_value(uint32_t a) { return (uint8_t)((0xA5BU >> a) & 1U); }

static uint32_t be16(const uint8_t *p) { return ((uint32_t)p[0] << 8) | p[1]; }

static void reset_memory(void)
{
    uint32_t i;

    (void)memset(&mem, 0, sizeof(mem));
    (void)memset(model_regs, 0, sizeof(model_regs));
    (void)memset(model_coils, 0, sizeof(model_coils));
    mem.guard0 = mem.guard1 = mem.guard2 = mem.guard3 = CANARY;
    mem.guard4 = mem.guard5 = mem.guard6 = mem.guard7 = CANARY;
    for (i = 0U; i < 5U; i++)
    {
        mem.fixed[i] = model_regs[200U + i] = (uint16_t)(0x7700U + i);
        mem.input[i] = input_value(i);
    }
    mem.discrete[0] = 0x5BU;
    mem.discrete[1] = 0x0AU;
}

static void check_memory(void)
{
    uint32_t i;

    CHECK((mem.guard0 == CANARY) && (mem.guard1 == CANARY) && (mem.guard2 == CANARY));
    CHECK((mem.guard3 == CANARY) && (mem.guard4 == CANARY) && (mem.guard5 == CANARY));
    CHECK((mem.guard6 == CANARY) && (mem.guard7 == CANARY));
    for (i = 0U; i < 10U; i++) { CHECK(mem.low[i] == model_regs[i]); }
    for (i = 0U; i < 130U; i++) { CHECK(mem.limited[i] == model_regs[10U + i]); }
    for (i = 0U; i < 5U; i++) { CHECK(mem.fixed[i] == model_regs[200U + i]); }
    for (i = 0U; i < 6U; i++) { CHECK(mem.top[i] == model_regs[65530U + i]); }
    for (i = 0U; i < 5U; i++) { CHECK(mem.input[i] == input_value(i)); }
    for (i = 0U; i < 256U; i++) { CHECK(((mem.coils[i / 8U] >> (i % 8U)) & 1U) == model_coils[i]); }
    for (i = 0U; i < 8U; i++) { CHECK(((mem.top_coils[0] >> i) & 1U) == model_coils[65528U + i]); }
    CHECK((mem.discrete[0] == 0x5BU) && (mem.discrete[1] == 0x0AU));
}

#define BIT(code) (1U << (code)) /* set of allowed exception codes */

/** The exception that writing @p value to register @p a must give, or 0. */
static unsigned write_fault(uint32_t a, uint32_t value)
{
    if (!reg_mapped(a) || ((a >= 200U) && (a < 205U))) { return BIT(2); }
    return ((a >= 10U) && (a < 140U) && (value >= 1000U)) ? BIT(3) : 0U;
}

/**
 * Apply a request to the model and build the expected response in @p out.
 * Returns its length, or 0 with the allowed exception codes in @p exc.
 * More than one code is allowed if a write has several faults at once.
 */
static size_t model_request(const uint8_t *req, size_t len, uint8_t *out, unsigned *exc)
{
    uint8_t fc = req[0];
    uint32_t start;
    uint32_t qty;
    uint32_t i;
    int is_bits = (fc == 1U) || (fc == 2U);

    *exc = 0U;
    if (!(((fc >= 1U) && (fc <= 6U)) || (fc == 15U) || (fc == 16U) || (fc == 22U) || (fc == 23U)))
    {
        *exc = BIT(1);
        return 0U;
    }
    if ((len < 5U) || ((fc <= 6U) && (len != 5U)))
    {
        *exc = BIT(3);
        return 0U;
    }
    start = be16(&req[1]);
    qty = be16(&req[3]);
    out[0] = fc;

    if (fc == 22U)
    {
        uint32_t and_mask = qty;
        uint32_t value = 0U;

        if (len != 7U)
        {
            *exc = BIT(3);
            return 0U;
        }
        for (i = 0U; i < 16U; i++) /* bit by bit: from the register or from the OR mask */
        {
            uint32_t from = (((and_mask >> i) & 1U) != 0U) ? model_regs[start] : be16(&req[5]);

            value |= from & (1U << i);
        }
        *exc = write_fault(start, value);
        if (*exc != 0U)
        {
            return 0U;
        }
        model_regs[start] = (uint16_t)value;
        (void)memcpy(&out[1], &req[1], 6U);
        return 7U;
    }
    if (fc == 23U)
    {
        uint32_t to;
        uint32_t count;

        if ((len < 10U) || (qty == 0U) || (qty > 125U))
        {
            *exc = BIT(3);
            return 0U;
        }
        to = be16(&req[5]);
        count = be16(&req[7]);
        if ((count == 0U) || (count > 121U) || (req[9] != (2U * count)) || (len != (10U + (2U * count))))
        {
            *exc = BIT(3);
            return 0U;
        }
        for (i = 0U; i < qty; i++) { *exc |= reg_mapped(start + i) ? 0U : BIT(2); }
        for (i = 0U; i < count; i++) { *exc |= write_fault(to + i, be16(&req[10U + (2U * i)])); }
        if (*exc != 0U)
        {
            return 0U; /* and nothing may have changed */
        }
        for (i = 0U; i < count; i++) { model_regs[to + i] = (uint16_t)be16(&req[10U + (2U * i)]); }
        out[1] = (uint8_t)(2U * qty);
        for (i = 0U; i < qty; i++)
        {
            out[2U + (2U * i)] = (uint8_t)(model_regs[start + i] >> 8);
            out[3U + (2U * i)] = (uint8_t)model_regs[start + i];
        }
        return 2U + (2U * qty);
    }

    if (fc <= 4U)
    {
        uint32_t bytes = is_bits ? ((qty + 7U) / 8U) : (qty * 2U);

        if ((qty == 0U) || (qty > (is_bits ? 2000U : 125U)))
        {
            *exc = BIT(3);
            return 0U;
        }
        (void)memset(&out[1], 0, 1U + bytes);
        out[1] = (uint8_t)bytes;
        for (i = 0U; i < qty; i++)
        {
            uint32_t a = start + i;
            int mapped = (a <= 65535U) && ((fc == 1U)   ? coil_mapped(a)
                                           : (fc == 2U) ? (a < 12U)
                                           : (fc == 3U) ? reg_mapped(a)
                                                        : (a < 5U));

            if (!mapped)
            {
                *exc = BIT(2);
                return 0U;
            }
            if (is_bits)
            {
                uint8_t bit = (fc == 1U) ? model_coils[a] : discrete_value(a);

                out[2U + (i / 8U)] |= (uint8_t)(bit << (i % 8U));
            }
            else
            {
                uint16_t value = (fc == 3U) ? model_regs[a] : input_value(a);

                out[2U + (2U * i)] = (uint8_t)(value >> 8);
                out[3U + (2U * i)] = (uint8_t)value;
            }
        }
        return 2U + bytes;
    }

    (void)memcpy(&out[1], &req[1], 4U); /* every write response echoes these fields */
    if (fc == 5U)
    {
        if ((qty != 0xFF00U) && (qty != 0U)) { *exc |= BIT(3); }
        if (!coil_mapped(start)) { *exc |= BIT(2); }
        if (*exc == 0U) { model_coils[start] = (qty != 0U) ? 1U : 0U; }
        return (*exc == 0U) ? 5U : 0U;
    }
    if (fc == 6U)
    {
        if (!reg_mapped(start) || ((start >= 200U) && (start < 205U))) { *exc = BIT(2); }
        else if ((start >= 10U) && (start < 140U) && (qty >= 1000U)) { *exc = BIT(3); }
        else { model_regs[start] = (uint16_t)qty; }
        return (*exc == 0U) ? 5U : 0U;
    }

    {
        uint32_t bytes = (fc == 15U) ? ((qty + 7U) / 8U) : (qty * 2U);

        if ((qty == 0U) || (qty > ((fc == 15U) ? 1968U : 123U)) || (len < 6U) ||
            (req[5] != bytes) || (len != (6U + bytes)))
        {
            *exc = BIT(3);
            return 0U;
        }
    }
    for (i = 0U; i < qty; i++)
    {
        uint32_t a = start + i;

        if (a > 65535U) { *exc |= BIT(2); }
        else if (fc == 15U) { *exc |= coil_mapped(a) ? 0U : BIT(2); }
        else if (!reg_mapped(a) || ((a >= 200U) && (a < 205U))) { *exc |= BIT(2); }
        else if ((a >= 10U) && (a < 140U) && (be16(&req[6U + (2U * i)]) >= 1000U)) { *exc |= BIT(3); }
    }
    if (*exc != 0U)
    {
        return 0U; /* and nothing may have changed */
    }
    for (i = 0U; i < qty; i++)
    {
        if (fc == 15U) { model_coils[start + i] = (uint8_t)((req[6U + (i / 8U)] >> (i % 8U)) & 1U); }
        else { model_regs[start + i] = (uint16_t)be16(&req[6U + (2U * i)]); }
    }
    return 5U;
}

static void run_frame(modbus_slave_t *inst, mock_transport_state_t *mock, const uint8_t *frame, size_t len)
{
    static uint8_t want[300];
    unsigned exc = 0U;
    size_t want_len = 0U;
    size_t i;
    int answered = 0;

    for (i = 0U; i < len; i++)
    {
        modbus_slave_on_byte_received(inst, frame[i]);
    }
    mock->tx_call_count = 0;
    mock_transport_advance_us(mock, 100000U);
    modbus_slave_poll(inst);

    if ((len >= 4U) && (len <= 256U) && ((frame[0] == 0U) || (frame[0] == SLAVE_ADDR)) &&
        (modbus_crc16(frame, len - 2U) == (uint16_t)(frame[len - 2U] | ((unsigned)frame[len - 1U] << 8))))
    {
        want_len = model_request(&frame[1], len - 3U, want, &exc);
        answered = (frame[0] != 0U);
    }

    CHECK(modbus_slave_get_state(inst) == MODBUS_STATE_IDLE);
    CHECK(mock->tx_call_count == answered);
    if (answered)
    {
        size_t n = mock->tx_len;

        CHECK((n >= 5U) && (n <= 256U));
        CHECK(modbus_crc16(mock->tx_buf, n) == 0U); /* CRC over data and CRC is 0 */
        CHECK(mock->tx_buf[0] == SLAVE_ADDR);
        if (want_len > 0U)
        {
            CHECK(n == (want_len + 3U));
            CHECK(memcmp(&mock->tx_buf[1], want, want_len) == 0);
        }
        else
        {
            CHECK(n == 5U);
            CHECK(mock->tx_buf[1] == (uint8_t)(frame[1] | 0x80U));
            CHECK((mock->tx_buf[2] < 8U) && ((exc & BIT(mock->tx_buf[2])) != 0U));
        }
    }
    check_memory();
}

/* The TCP connection. "carry" holds the bytes after the last complete message,
 * as the model sees the stream. */
static modbus_tcp_conn_t tcp_conn;
static uint8_t tcp_out[16384];
static size_t tcp_out_len;
static uint8_t carry[600];
static size_t carry_len;

static int tcp_send(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    CHECK((len >= 9U) && (len <= 260U) && (len <= (sizeof(tcp_out) - tcp_out_len)));
    (void)memcpy(&tcp_out[tcp_out_len], data, len);
    tcp_out_len += len;
    return 0;
}

static void open_tcp(void)
{
    const modbus_tcp_config_t cfg = {&regmap, tcp_send, NULL};

    CHECK(modbus_tcp_init(&tcp_conn, &cfg) == MODBUS_TCP_OK);
    carry_len = 0U;
}

/** Feed bytes to the connection, then compare all answers with the model. */
static void run_tcp(const uint8_t *data, size_t len, size_t piece)
{
    static uint8_t want[300];
    modbus_tcp_status_t status = MODBUS_TCP_OK;
    int want_close = 0;
    size_t pos;
    size_t out = 0U;

    tcp_out_len = 0U;
    for (pos = 0U; pos < len; pos += piece)
    {
        size_t n = ((len - pos) < piece) ? (len - pos) : piece;

        status = modbus_tcp_receive(&tcp_conn, &data[pos], n);
        CHECK((status == MODBUS_TCP_OK) || (status == MODBUS_TCP_ERR_CLOSE));
    }

    CHECK(len <= (sizeof(carry) - carry_len));
    (void)memcpy(&carry[carry_len], data, len);
    carry_len += len;
    pos = 0U;
    while ((carry_len - pos) >= 6U)
    {
        const uint8_t *msg = &carry[pos];
        size_t length = be16(&msg[4]);
        size_t want_len;
        unsigned exc;

        if ((length < 2U) || (length > 254U))
        {
            want_close = 1;
            break;
        }
        if ((carry_len - pos) < (6U + length))
        {
            break;
        }
        pos += 6U + length;
        if (be16(&msg[2]) != 0U)
        {
            continue; /* another protocol: no answer */
        }

        want_len = model_request(&msg[7], length - 1U, want, &exc);
        CHECK((tcp_out_len - out) >= 9U);
        CHECK(memcmp(&tcp_out[out], msg, 4U) == 0);
        CHECK(tcp_out[out + 6U] == msg[6]);
        if (want_len > 0U)
        {
            CHECK(be16(&tcp_out[out + 4U]) == (want_len + 1U));
            CHECK((tcp_out_len - out) >= (7U + want_len));
            CHECK(memcmp(&tcp_out[out + 7U], want, want_len) == 0);
            out += 7U + want_len;
        }
        else
        {
            CHECK(be16(&tcp_out[out + 4U]) == 3U);
            CHECK(tcp_out[out + 7U] == (uint8_t)(msg[7] | 0x80U));
            CHECK((tcp_out[out + 8U] < 8U) && ((exc & BIT(tcp_out[out + 8U])) != 0U));
            out += 9U;
        }
    }
    CHECK(out == tcp_out_len); /* and no answer more */
    CHECK((status == MODBUS_TCP_ERR_CLOSE) == (want_close != 0));
    check_memory();

    if (want_close)
    {
        open_tcp();
    }
    else
    {
        carry_len -= pos;
        (void)memmove(carry, &carry[pos], carry_len);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static modbus_slave_t inst;
    static mock_transport_state_t mock;
    modbus_slave_config_t cfg;
    size_t pos = 0U;

    reset_memory();
    mock_transport_reset(&mock);
    cfg.slave_address = SLAVE_ADDR;
    cfg.regmap = &regmap;
    cfg.transport = mock_transport_make(&mock);
    cfg.baud_rate = 19200U;
    cfg.bits_per_char = 11U;
    CHECK(modbus_slave_init(&inst, &cfg) == MODBUS_SLAVE_OK);
    open_tcp();

    while ((size - pos) > 2U)
    {
        uint8_t frame[260];
        uint8_t mode = data[pos];
        size_t len = data[pos + 1U];

        pos += 2U;
        if (len > (size - pos)) { len = size - pos; }
        if (len == 0U) { continue; }
        (void)memcpy(frame, &data[pos], len);
        pos += len;
        if ((mode & 8U) != 0U)
        {
            uint8_t msg[6 + 260] = {(uint8_t)pos, mode, 0U, 0U, 0U, (uint8_t)len};
            size_t head = ((mode & 1U) != 0U) ? 6U : 0U;

            if (head != 0U) { open_tcp(); } /* in step again, whatever came before */
            (void)memcpy(&msg[head], frame, len);
            run_tcp(msg, head + len, ((mode >> 4) == 15U) ? sizeof(msg) : (1U + (size_t)(mode >> 4)));
            continue;
        }
        if ((mode & 2U) != 0U) { frame[0] = SLAVE_ADDR; }
        if ((mode & 4U) != 0U) { frame[0] = MODBUS_BROADCAST_ADDRESS; }
        if ((mode & 1U) != 0U)
        {
            uint16_t crc = modbus_crc16(frame, len);

            frame[len++] = (uint8_t)crc;
            frame[len++] = (uint8_t)(crc >> 8);
        }
        run_frame(&inst, &mock, frame, len);
    }
    return 0;
}

#ifndef FUZZ_LIBFUZZER

static uint32_t rng_state;

static uint32_t rnd(uint32_t below)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state % below;
}

static uint32_t near_an_edge(void)
{
    static const uint32_t edges[] = {0U, 5U, 10U, 12U, 140U, 200U, 205U, 256U, 65528U, 65530U, 65535U};

    return (edges[rnd(11U)] + rnd(7U) + 65533U) % 65536U;
}

/** Mostly well-formed requests near the limits, because random bytes alone
 * hardly ever pass the first checks. Returns the record length. */
static size_t random_record(uint8_t *rec)
{
    static const uint8_t codes[] = {1U, 2U, 3U, 4U, 5U, 6U, 15U, 16U, 22U, 23U};
    uint8_t *f = &rec[2];
    uint32_t qty = (rnd(4U) == 0U) ? near_an_edge() : (1U + rnd((rnd(2U) == 0U) ? 8U : 130U));
    uint32_t start = near_an_edge();
    size_t len = 6U;
    size_t i;

    for (i = 0U; i < 255U; i++) { f[i] = (uint8_t)rnd(256U); }
    rec[0] = (rnd(20U) == 0U) ? (uint8_t)rnd(8U) : (uint8_t)((rnd(10U) == 0U) ? 5U : 3U);
    if (rnd(10U) == 0U)
    {
        len = 1U + rnd(255U); /* arbitrary bytes */
    }
    else
    {
        f[1] = codes[rnd(10U)];
        f[2] = (uint8_t)(start >> 8);
        f[3] = (uint8_t)start;
        if (f[1] == 5U) { qty = (rnd(8U) == 0U) ? rnd(65536U) : ((rnd(2U) == 0U) ? 0xFF00U : 0U); }
        f[4] = (uint8_t)(qty >> 8);
        f[5] = (uint8_t)qty;
        if (f[1] == 22U)
        {
            len = 8U;
            /* Usually a result that the validator accepts. */
            if (rnd(4U) != 0U) { f[4] = 0U; f[6] = (uint8_t)rnd(3U); }
        }
        else if (f[1] == 23U)
        {
            uint32_t to = near_an_edge();
            uint32_t count = (rnd(8U) == 0U) ? (119U + rnd(5U)) : (1U + rnd((rnd(2U) == 0U) ? 8U : 121U));

            f[6] = (uint8_t)(to >> 8);
            f[7] = (uint8_t)to;
            f[8] = 0U;
            f[9] = (uint8_t)count;
            f[10] = (uint8_t)(2U * count);
            len = 11U + (2U * count);
            if (rnd(4U) != 0U)
            {
                for (i = 11U; i < len; i += 2U) { f[i] = (uint8_t)rnd(3U); }
            }
        }
        else if (f[1] >= 15U)
        {
            uint32_t bytes = (f[1] == 15U) ? ((qty + 7U) / 8U) : (qty * 2U);

            if (bytes > 246U) { bytes = 246U; }
            f[6] = (uint8_t)bytes;
            len = 7U + bytes;
            /* Usually values that the validator accepts. */
            if ((f[1] == 16U) && (rnd(4U) != 0U))
            {
                for (i = 7U; i < len; i += 2U) { f[i] = (uint8_t)rnd(3U); }
            }
        }
        if (rnd(20U) == 0U) { len = 1U + rnd((uint32_t)len); } /* cut off */
    }
    rec[1] = (uint8_t)len;
    if (rnd(3U) == 0U)
    {
        rec[0] = (uint8_t)(8U | (rnd(16U) << 4) | 1U);
        if ((rnd(4U) == 0U) && (len <= 249U))
        {
            /* The same request with a header of its own, which may be wrong. The
             * stream then goes on, so a cut-off record joins the next one. */
            (void)memmove(&f[6], f, len);
            (void)memset(f, 0, 6U);
            f[1] = (uint8_t)rnd(256U);
            f[5] = (uint8_t)len;
            if (rnd(10U) == 0U) { f[rnd(6U)] = (uint8_t)rnd(256U); }
            rec[0] &= 0xFEU;
            len += 6U;
            rec[1] = (uint8_t)len;
        }
    }
    return len + 2U;
}

int main(int argc, char **argv)
{
    unsigned long frames = (argc > 1) ? strtoul(argv[1], NULL, 10) : 200000UL;
    unsigned long done = 0UL;

    rng_state = (argc > 2) ? (uint32_t)strtoul(argv[2], NULL, 10) : 20261229U;
    if (rng_state == 0U) { rng_state = 1U; }
    while (done < frames)
    {
        static uint8_t input[20 * 260];
        size_t len = 0U;
        int i;

        for (i = 0; i < 20; i++) { len += random_record(&input[len]); }
        (void)LLVMFuzzerTestOneInput(input, len);
        done += 20UL;
    }
    (void)printf("fuzz_slave: %lu frames checked, 0 failed\n", done);
    return 0;
}

#endif /* FUZZ_LIBFUZZER */
