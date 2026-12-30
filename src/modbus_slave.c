/**
 * @file modbus_slave.c
 * @brief Modbus RTU slave protocol engine: framing, timing,
 * CRC validation and address check. The function codes are in modbus_pdu.c.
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
 */
#include "modbus_slave.h"
#include "modbus_crc.h"
#include "modbus_pdu.h"

#include <string.h>

#define MODBUS_MIN_FRAME_LEN ((size_t)4U) /* addr + func + 2 CRC bytes */

#define MODBUS_UNICAST_MIN_ADDR ((uint8_t)1U)
#define MODBUS_UNICAST_MAX_ADDR ((uint8_t)247U)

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

        resp_pdu_len = modbus_pdu_dispatch(inst->config.regmap, pdu, pdu_len, &inst->tx_buf[1]);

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
