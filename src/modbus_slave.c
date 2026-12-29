/**
 * @file modbus_slave.c
 * @brief Modbus RTU slave protocol engine: framing, CRC validation,
 * function-code dispatch, and exception handling.
 *
 * Design choices that affect observable behavior (documented in detail in
 * docs/low-level-design.md):
 *
 *  - A frame shorter than 4 bytes (minimum: address + function + 2 CRC
 *    bytes) cannot be reliably parsed at all and is silently discarded
 *    (no response), matching how a real RTU slave treats line noise.
 *  - A frame that fails CRC validation is silently discarded (no
 *    response), per the Modbus over Serial Line specification.
 *  - A frame addressed to neither this slave nor the broadcast address
 *    (0) is silently discarded (no response).
 *  - A frame that passes CRC/address checks but whose PDU length does not
 *    exactly match what the function code requires (e.g. a truncated
 *    "Read Holding Registers" request missing its quantity field) is
 *    answered with an ILLEGAL_DATA_VALUE exception, since at that point
 *    the frame is known to be addressed to us and CRC-valid, so silence
 *    would leave a master retrying forever against a well-formed-looking
 *    but unanswerable request.
 *  - Multi-register/multi-coil writes validate every target location
 *    before applying any of them, so a rejected write has no partial
 *    side effects (see modbus_regmap.c).
 */
#include "modbus_slave.h"
#include "modbus_crc.h"

#include <string.h>

/* --- Modbus protocol limits (Modbus Application Protocol spec) ------ */
#define MODBUS_MAX_READ_COILS ((uint16_t)2000U)
#define MODBUS_MAX_READ_REGISTERS ((uint16_t)125U)
#define MODBUS_MAX_WRITE_COILS ((uint16_t)1968U)
#define MODBUS_MAX_WRITE_REGISTERS ((uint16_t)123U)

#define MODBUS_COIL_ON_WIRE ((uint16_t)0xFF00U)
#define MODBUS_COIL_OFF_WIRE ((uint16_t)0x0000U)

#define MODBUS_MIN_FRAME_LEN ((size_t)4U) /* addr + func + 2 CRC bytes */

#define MODBUS_UNICAST_MIN_ADDR ((uint8_t)1U)
#define MODBUS_UNICAST_MAX_ADDR ((uint8_t)247U)

static uint16_t read_u16_be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void write_u16_be(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)(value & 0xFFU);
}

/** Map a register-map status code to the Modbus exception it represents. */
static modbus_exception_code_t regmap_status_to_exception(modbus_regmap_status_t status)
{
    switch (status)
    {
        case MODBUS_REGMAP_OK:
            return (modbus_exception_code_t)0; /* caller must not use this on OK */
        case MODBUS_REGMAP_ERR_BAD_ADDRESS:
            return MODBUS_EXC_ILLEGAL_DATA_ADDRESS;
        case MODBUS_REGMAP_ERR_READ_ONLY:
            return MODBUS_EXC_ILLEGAL_DATA_ADDRESS;
        case MODBUS_REGMAP_ERR_REJECTED_VALUE:
        default:
            return MODBUS_EXC_ILLEGAL_DATA_VALUE;
    }
}

/* ------------------------------------------------------------------- */
/* Function code handlers. Each returns the PDU length written into tx   */
/* (tx[0] = function code, tx[1..] = data), or 0 and sets *exc on error. */
/* ------------------------------------------------------------------- */

static size_t handle_read_bits(const modbus_coil_block_t *blocks, size_t block_count,
                                const uint8_t *req, size_t req_len,
                                uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t start_addr;
    uint16_t qty;
    uint8_t byte_count;
    modbus_regmap_status_t status;

    if (req_len != 5U) /* func + start(2) + qty(2) */
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    start_addr = read_u16_be(&req[1]);
    qty = read_u16_be(&req[3]);

    if ((qty == 0U) || (qty > MODBUS_MAX_READ_COILS))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    byte_count = (uint8_t)((qty + 7U) / 8U);

    tx[0] = req[0];
    tx[1] = byte_count;
    (void)memset(&tx[2], 0, (size_t)byte_count);

    status = modbus_regmap_read_coils(blocks, block_count, start_addr, qty, &tx[2]);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    return (size_t)2U + (size_t)byte_count;
}

static size_t handle_read_registers(const modbus_register_block_t *blocks, size_t block_count,
                                     const uint8_t *req, size_t req_len,
                                     uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t start_addr;
    uint16_t qty;
    uint16_t values[MODBUS_MAX_READ_REGISTERS];
    modbus_regmap_status_t status;
    uint16_t i;

    if (req_len != 5U)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    start_addr = read_u16_be(&req[1]);
    qty = read_u16_be(&req[3]);

    if ((qty == 0U) || (qty > MODBUS_MAX_READ_REGISTERS))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    status = modbus_regmap_read_registers(blocks, block_count, start_addr, qty, values);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    tx[0] = req[0];
    tx[1] = (uint8_t)(qty * 2U);
    for (i = 0U; i < qty; i++)
    {
        write_u16_be(&tx[2U + ((size_t)i * 2U)], values[i]);
    }

    return (size_t)2U + ((size_t)qty * 2U);
}

static size_t handle_write_single_coil(const modbus_coil_block_t *blocks, size_t block_count,
                                        const uint8_t *req, size_t req_len,
                                        uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t addr;
    uint16_t wire_value;
    uint8_t bit_value;
    modbus_regmap_status_t status;

    if (req_len != 5U) /* func + addr(2) + value(2) */
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    addr = read_u16_be(&req[1]);
    wire_value = read_u16_be(&req[3]);

    if (wire_value == MODBUS_COIL_ON_WIRE)
    {
        bit_value = 1U;
    }
    else if (wire_value == MODBUS_COIL_OFF_WIRE)
    {
        bit_value = 0U;
    }
    else
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    status = modbus_regmap_write_coil(blocks, block_count, addr, bit_value);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    /* Success response echoes the request PDU verbatim. */
    (void)memcpy(tx, req, req_len);
    return req_len;
}

static size_t handle_write_single_register(const modbus_register_block_t *blocks, size_t block_count,
                                            const uint8_t *req, size_t req_len,
                                            uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t addr;
    uint16_t value;
    modbus_regmap_status_t status;

    if (req_len != 5U)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    addr = read_u16_be(&req[1]);
    value = read_u16_be(&req[3]);

    status = modbus_regmap_write_register(blocks, block_count, addr, value);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    (void)memcpy(tx, req, req_len);
    return req_len;
}

static size_t handle_write_multiple_coils(const modbus_coil_block_t *blocks, size_t block_count,
                                           const uint8_t *req, size_t req_len,
                                           uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t start_addr;
    uint16_t qty;
    uint8_t byte_count;
    modbus_regmap_status_t status;

    if (req_len < 6U) /* func + start(2) + qty(2) + bytecount(1) */
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    start_addr = read_u16_be(&req[1]);
    qty = read_u16_be(&req[3]);
    byte_count = req[5];

    if ((qty == 0U) || (qty > MODBUS_MAX_WRITE_COILS))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }
    if ((uint16_t)byte_count != (uint16_t)((qty + 7U) / 8U))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }
    if (req_len != (size_t)6U + (size_t)byte_count)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    status = modbus_regmap_write_coils(blocks, block_count, start_addr, qty, &req[6]);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    tx[0] = req[0];
    write_u16_be(&tx[1], start_addr);
    write_u16_be(&tx[3], qty);
    return 5U;
}

static size_t handle_write_multiple_registers(const modbus_register_block_t *blocks, size_t block_count,
                                               const uint8_t *req, size_t req_len,
                                               uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t start_addr;
    uint16_t qty;
    uint8_t byte_count;
    uint16_t values[MODBUS_MAX_WRITE_REGISTERS];
    uint16_t i;
    modbus_regmap_status_t status;

    if (req_len < 6U)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    start_addr = read_u16_be(&req[1]);
    qty = read_u16_be(&req[3]);
    byte_count = req[5];

    if ((qty == 0U) || (qty > MODBUS_MAX_WRITE_REGISTERS))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }
    if ((uint16_t)byte_count != (uint16_t)(qty * 2U))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }
    if (req_len != (size_t)6U + (size_t)byte_count)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    for (i = 0U; i < qty; i++)
    {
        values[i] = read_u16_be(&req[6U + ((size_t)i * 2U)]);
    }

    /* qty is at least 1 here, so the loop above has filled the values that are read. */
    /* cppcheck-suppress uninitvar */
    status = modbus_regmap_write_registers(blocks, block_count, start_addr, qty, values);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    tx[0] = req[0];
    write_u16_be(&tx[1], start_addr);
    write_u16_be(&tx[3], qty);
    return 5U;
}

/**
 * @brief Dispatch a validated (address-matched, CRC-good) request PDU to
 * the correct function-code handler and produce a response PDU.
 *
 * @param req      Request PDU (req[0] = function code).
 * @param req_len  Length of the request PDU.
 * @param tx       Output buffer for the response PDU (tx[0] = function
 *                 code, possibly with the exception bit set).
 * @return size_t  Length of the response PDU written to tx.
 */
static size_t dispatch_pdu(const modbus_regmap_t *regmap, const uint8_t *req, size_t req_len, uint8_t *tx)
{
    uint8_t function_code = req[0];
    modbus_exception_code_t exc = MODBUS_EXC_SLAVE_DEVICE_FAILURE;
    size_t resp_len = 0U;

    switch ((modbus_function_code_t)function_code)
    {
        case MODBUS_FC_READ_COILS:
            resp_len = handle_read_bits(regmap->coils, regmap->coil_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_READ_DISCRETE_INPUTS:
            resp_len = handle_read_bits(regmap->discrete_inputs, regmap->discrete_input_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_READ_HOLDING_REGISTERS:
            resp_len = handle_read_registers(regmap->holding_regs, regmap->holding_reg_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_READ_INPUT_REGISTERS:
            resp_len = handle_read_registers(regmap->input_regs, regmap->input_reg_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_WRITE_SINGLE_COIL:
            resp_len = handle_write_single_coil(regmap->coils, regmap->coil_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_WRITE_SINGLE_REGISTER:
            resp_len = handle_write_single_register(regmap->holding_regs, regmap->holding_reg_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_WRITE_MULTIPLE_COILS:
            resp_len = handle_write_multiple_coils(regmap->coils, regmap->coil_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_WRITE_MULTIPLE_REGISTERS:
            resp_len = handle_write_multiple_registers(regmap->holding_regs, regmap->holding_reg_block_count, req, req_len, tx, &exc);
            break;
        default:
            exc = MODBUS_EXC_ILLEGAL_FUNCTION;
            resp_len = 0U;
            break;
    }

    if (resp_len == 0U)
    {
        tx[0] = (uint8_t)(function_code | 0x80U);
        tx[1] = (uint8_t)exc;
        resp_len = 2U;
    }

    return resp_len;
}

/* ------------------------------------------------------------------- */
/* Framing / timing / public API                                        */
/* ------------------------------------------------------------------- */

static uint32_t compute_char_time_us(uint32_t baud_rate, uint8_t bits_per_char)
{
    /* char_time_us = bits_per_char * 1,000,000 / baud_rate, using 64-bit
     * intermediate arithmetic to avoid overflow at low baud rates with a
     * wide character (worst case here: 11 * 1,000,000 fits in 32 bits
     * comfortably, but we use uint64_t for headroom and portability). */
    uint64_t numerator = (uint64_t)bits_per_char * 1000000ULL;

    return (uint32_t)(numerator / (uint64_t)baud_rate);
}

modbus_slave_status_t modbus_slave_init(modbus_slave_t *inst, const modbus_slave_config_t *config)
{
    if ((inst == NULL) || (config == NULL))
    {
        return MODBUS_SLAVE_ERR_INVALID_ARG;
    }
    if (config->regmap == NULL)
    {
        return MODBUS_SLAVE_ERR_INVALID_ARG;
    }
    if ((config->transport.transmit == NULL) || (config->transport.get_time_us == NULL))
    {
        return MODBUS_SLAVE_ERR_INVALID_ARG;
    }
    if ((config->slave_address < MODBUS_UNICAST_MIN_ADDR) || (config->slave_address > MODBUS_UNICAST_MAX_ADDR))
    {
        return MODBUS_SLAVE_ERR_INVALID_ARG;
    }
    if (config->baud_rate == 0U)
    {
        return MODBUS_SLAVE_ERR_INVALID_ARG;
    }
    if (config->bits_per_char == 0U)
    {
        return MODBUS_SLAVE_ERR_INVALID_ARG;
    }

    {
        /* Copied first: config may be &inst->config, to start again. */
        const modbus_slave_config_t copy = *config;

        (void)memset(inst, 0, sizeof(*inst));
        inst->config = copy;
        config = &inst->config;
    }
    inst->state = MODBUS_STATE_IDLE;

    {
        uint32_t char_time_us = compute_char_time_us(config->baud_rate, config->bits_per_char);

        inst->char_time_us = char_time_us;

        if (config->baud_rate > 19200U)
        {
            /* Modbus over Serial Line spec: above 19200 bps, use the
             * fixed timings for 19200 bps instead of scaling further, to
             * avoid unrealistically short silence windows. */
            inst->t1_5_us = 750U;
            inst->t3_5_us = 1750U;
        }
        else
        {
            inst->t1_5_us = (char_time_us * 3U) / 2U;
            inst->t3_5_us = (char_time_us * 7U) / 2U;
        }
    }

    return MODBUS_SLAVE_OK;
}

void modbus_slave_set_strict_gap(modbus_slave_t *inst, int enabled)
{
    if (inst != NULL)
    {
        inst->strict_gap = (enabled != 0) ? 1 : 0;
    }
}

/**
 * @brief Tell whether a byte that comes "gap_us" after the previous one starts
 * a new frame although modbus_slave_poll() has not collected the last one yet.
 *
 * Silence alone does not decide: a FIFO or DMA port may deliver one frame in
 * pieces. The bytes held so far must also be a whole frame, or be useless.
 */
static int starts_new_frame(const modbus_slave_t *inst, uint32_t gap_us)
{
    size_t held = inst->rx_len;

    if (gap_us < (inst->t3_5_us + inst->char_time_us))
    {
        return 0;
    }
    if (inst->strict_gap || inst->rx_overflow)
    {
        return 1;
    }

    /* The CRC over a frame and its own CRC is zero. */
    return ((held >= MODBUS_MIN_FRAME_LEN) && (modbus_crc16(inst->rx_buf, held) == 0U)) ? 1 : 0;
}

void modbus_slave_on_byte_received(modbus_slave_t *inst, uint8_t byte)
{
    uint32_t now_us;
    uint32_t gap_us;

    if (inst == NULL)
    {
        return;
    }

    if ((inst->state == MODBUS_STATE_PROCESSING) || (inst->state == MODBUS_STATE_RESPONDING))
    {
        return; /* rx_buf belongs to modbus_slave_poll() until it is IDLE again. */
    }

    now_us = inst->config.transport.get_time_us(inst->config.transport.ctx);
    gap_us = (uint32_t)(now_us - inst->last_byte_time_us);

    if (inst->state != MODBUS_STATE_RECEIVING)
    {
        inst->state = MODBUS_STATE_RECEIVING;
        inst->rx_len = 0U;
        inst->rx_overflow = 0;
        inst->rx_gap = 0;
    }
    else if (starts_new_frame(inst, gap_us))
    {
        /* The bus has moved on while poll() was not running. An answer to the
         * old frame would come too late and collide with this one. */
        inst->rx_len = 0U;
        inst->rx_overflow = 0;
        inst->rx_gap = 0;
        inst->stat_frames_missed++;
    }
    else if (inst->strict_gap && (gap_us > (inst->t1_5_us + inst->char_time_us)))
    {
        /* Both times are taken when a byte is complete, so they are one
         * character apart even without any silence in between. */
        inst->rx_gap = 1;
    }

    if (inst->rx_len < MODBUS_RTU_MAX_ADU_SIZE)
    {
        inst->rx_buf[inst->rx_len] = byte;
        inst->rx_len++;
    }
    else
    {
        inst->rx_overflow = 1;
    }

    inst->last_byte_time_us = now_us;
    inst->has_last_byte_time = 1;
}

/**
 * @brief Validate and dispatch one fully-received frame sitting in
 * inst->rx_buf[0 .. inst->rx_len), transmitting a response if required.
 */
static void process_pending_frame(modbus_slave_t *inst)
{
    const uint8_t *frame = inst->rx_buf;
    size_t frame_len = inst->rx_len;
    uint8_t address;
    int is_broadcast;

    inst->stat_frames_received++;

    if (inst->rx_gap)
    {
        inst->stat_gap_errors++;
        return; /* Bytes with too much silence between them are not one frame. */
    }

    if (inst->rx_overflow || (frame_len < MODBUS_MIN_FRAME_LEN) || (frame_len > MODBUS_RTU_MAX_ADU_SIZE))
    {
        return; /* Unparseable; silently discarded per RTU convention. */
    }

    {
        uint16_t computed_crc = modbus_crc16(frame, frame_len - 2U);
        uint16_t received_crc = (uint16_t)((uint16_t)frame[frame_len - 1U] << 8) | (uint16_t)frame[frame_len - 2U];

        if (computed_crc != received_crc)
        {
            inst->stat_crc_errors++;
            return;
        }
    }

    address = frame[0];
    is_broadcast = (address == MODBUS_BROADCAST_ADDRESS) ? 1 : 0;

    if ((!is_broadcast) && (address != inst->config.slave_address))
    {
        inst->stat_address_mismatch++;
        return;
    }

    {
        size_t pdu_len = frame_len - 3U; /* exclude address + 2 CRC bytes */
        const uint8_t *pdu = &frame[1];
        size_t resp_pdu_len;

        resp_pdu_len = dispatch_pdu(inst->config.regmap, pdu, pdu_len, &inst->tx_buf[1]);

        if (resp_pdu_len >= 1U)
        {
            if ((inst->tx_buf[1] & 0x80U) != 0U)
            {
                inst->stat_exceptions_sent++;
            }
            else
            {
                inst->stat_frames_ok++;
            }
        }

        if (!is_broadcast)
        {
            size_t total_len;
            uint16_t crc;

            inst->tx_buf[0] = inst->config.slave_address;
            total_len = 1U + resp_pdu_len;

            crc = modbus_crc16(inst->tx_buf, total_len);
            inst->tx_buf[total_len] = (uint8_t)(crc & 0xFFU);
            inst->tx_buf[total_len + 1U] = (uint8_t)(crc >> 8);
            total_len += 2U;

            inst->state = MODBUS_STATE_RESPONDING;
            (void)inst->config.transport.transmit(inst->config.transport.ctx, inst->tx_buf, total_len);
        }
        /* Broadcast requests are processed above (stats already updated)
         * but intentionally never produce a transmitted response, per the
         * Modbus over Serial Line specification. */
    }
}

void modbus_slave_poll(modbus_slave_t *inst)
{
    uint32_t last_byte_time_us;
    uint32_t elapsed;
    size_t rx_len;

    if (inst == NULL)
    {
        return;
    }
    if (inst->state != MODBUS_STATE_RECEIVING)
    {
        return;
    }
    if (!inst->has_last_byte_time)
    {
        return;
    }

    /* A receive interrupt can run between any two of these statements. Read
     * the byte time before the clock: the other way round, a byte arriving in
     * between would be newer than "now", and the unsigned difference would
     * wrap to a huge value that looks like a long silence. */
    rx_len = inst->rx_len;
    last_byte_time_us = inst->last_byte_time_us;
    elapsed = (uint32_t)(inst->config.transport.get_time_us(inst->config.transport.ctx) -
                         last_byte_time_us); /* unsigned wraparound-safe */

    if (elapsed < inst->t3_5_us)
    {
        return;
    }

    /* Claim the frame first, so the interrupt stops writing to it, and then
     * check that no byte arrived since the values above were read. This also
     * catches a value that was read half-updated on an 8- or 16-bit CPU. */
    inst->state = MODBUS_STATE_PROCESSING;
    if ((inst->rx_len != rx_len) || (inst->last_byte_time_us != last_byte_time_us))
    {
        inst->state = MODBUS_STATE_RECEIVING;
        return;
    }

    process_pending_frame(inst);

    inst->rx_len = 0U;
    inst->rx_overflow = 0;
    inst->has_last_byte_time = 0;
    inst->state = MODBUS_STATE_IDLE; /* last: hands the buffer back to the interrupt */
}

modbus_slave_state_t modbus_slave_get_state(const modbus_slave_t *inst)
{
    if (inst == NULL)
    {
        return MODBUS_STATE_IDLE;
    }
    return inst->state;
}
