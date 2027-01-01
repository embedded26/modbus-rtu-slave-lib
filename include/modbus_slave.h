/**
 * @file modbus_slave.h
 * @brief Transport-agnostic Modbus RTU slave protocol engine.
 *
 * This header defines the public API for a single Modbus RTU slave
 * instance. The engine is driven from the application/port in one of two
 * styles:
 *
 *  - Interrupt-driven: call modbus_slave_on_byte_received() from the UART
 *    RX interrupt handler as each byte arrives, and call
 *    modbus_slave_poll() regularly (e.g. from the main loop or a timer
 *    tick) so the engine can detect the end-of-frame inter-character
 *    silence and dispatch the completed request.
 *  - Polling: in the main loop, check the UART for a received byte, pass
 *    each one to modbus_slave_on_byte_received(), and call
 *    modbus_slave_poll() as above. No interrupt is needed.
 *
 * The engine itself performs no I/O other than through the
 * modbus_transport_t supplied at init time, allocates no memory (all
 * state lives in the caller-owned modbus_slave_t instance), never
 * recurses, and uses only bounded loops -- see docs/architecture.md and
 * docs/low-level-design.md for the full design rationale.
 */
#ifndef MODBUS_SLAVE_H
#define MODBUS_SLAVE_H

#include <stddef.h>
#include <stdint.h>

#include "modbus_regmap.h"
#include "modbus_transport.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Maximum Modbus RTU ADU (Application Data Unit) size in bytes, per the
 * Modbus over Serial Line specification: 1 (address) + 253 (PDU) + 2
 * (CRC) = 256. */
#define MODBUS_RTU_MAX_ADU_SIZE ((size_t)256U)

/** Broadcast slave address: process the request but send no response. */
#define MODBUS_BROADCAST_ADDRESS ((uint8_t)0U)

/** Supported Modbus function codes. */
typedef enum modbus_function_code_e
{
    MODBUS_FC_READ_COILS = 0x01,
    MODBUS_FC_READ_DISCRETE_INPUTS = 0x02,
    MODBUS_FC_READ_HOLDING_REGISTERS = 0x03,
    MODBUS_FC_READ_INPUT_REGISTERS = 0x04,
    MODBUS_FC_WRITE_SINGLE_COIL = 0x05,
    MODBUS_FC_WRITE_SINGLE_REGISTER = 0x06,
    MODBUS_FC_WRITE_MULTIPLE_COILS = 0x0F,
    MODBUS_FC_WRITE_MULTIPLE_REGISTERS = 0x10,
    MODBUS_FC_MASK_WRITE_REGISTER = 0x16,
    MODBUS_FC_READ_WRITE_MULTIPLE_REGISTERS = 0x17
} modbus_function_code_t;

/** Modbus exception codes (returned in the response with the function
 * code's high bit set). */
typedef enum modbus_exception_code_e
{
    MODBUS_EXC_ILLEGAL_FUNCTION = 0x01,
    MODBUS_EXC_ILLEGAL_DATA_ADDRESS = 0x02,
    MODBUS_EXC_ILLEGAL_DATA_VALUE = 0x03,
    MODBUS_EXC_SLAVE_DEVICE_FAILURE = 0x04
} modbus_exception_code_t;

/** Return/status codes for engine API calls (distinct from on-the-wire
 * Modbus exception codes above). */
typedef enum modbus_slave_status_e
{
    MODBUS_SLAVE_OK = 0,
    MODBUS_SLAVE_ERR_INVALID_ARG = 1,
    MODBUS_SLAVE_ERR_NOT_READY = 2
} modbus_slave_status_t;

/** Internal frame-reception state machine states, exposed for
 * introspection/testing; applications should not set this directly. */
typedef enum modbus_slave_state_e
{
    MODBUS_STATE_IDLE = 0,       /**< Waiting for the first byte of a new frame. */
    MODBUS_STATE_RECEIVING = 1,  /**< Accumulating bytes of an in-progress frame. */
    MODBUS_STATE_PROCESSING = 2, /**< Inter-frame silence seen; validating/dispatching. */
    MODBUS_STATE_RESPONDING = 3  /**< Response has been handed to the transport. */
} modbus_slave_state_t;

/**
 * @brief Static configuration for one Modbus RTU slave instance.
 */
typedef struct modbus_slave_config_s
{
    uint8_t slave_address;              /**< This device's Modbus address (1-247). */
    const modbus_regmap_t *regmap;       /**< Register/coil map (not owned/copied). */
    modbus_transport_t transport;        /**< Transport vtable (copied by value). */

    /**
     * Serial baud rate, used only to compute the Modbus RTU 3.5-character
     * inter-frame silence threshold (and the 1.5-character inter-byte
     * threshold) per the Modbus over Serial Line specification. For baud
     * rates > 19200 bps, the spec fixes the timings at 1750 us / 750 us
     * regardless of baud rate; this is handled automatically.
     */
    uint32_t baud_rate;

    /**
     * Bits per serial character (start + data + parity + stop), typically
     * 10 for 8N1 (1 start + 8 data + 1 stop), or 11 for 8E1 and 8O1 (one
     * parity bit) and 8N2 (a second stop bit). Used with baud_rate to compute timing.
     */
    uint8_t bits_per_char;
} modbus_slave_config_t;

/**
 * @brief One Modbus RTU slave instance. All fields are considered private;
 * applications declare an instance (statically or on the stack) and pass
 * its address to the API, but must not read or write fields directly.
 */
typedef struct modbus_slave_s
{
    modbus_slave_config_t config;

    uint8_t rx_buf[MODBUS_RTU_MAX_ADU_SIZE];
    /* The volatile fields are shared between the receive interrupt and
     * modbus_slave_poll(). "state" says who owns them: the interrupt while
     * IDLE or RECEIVING, poll() while PROCESSING or RESPONDING. */
    volatile size_t rx_len;
    volatile int rx_overflow;   /**< Set if more bytes arrived than rx_buf can hold. */
    volatile int rx_gap;        /**< Set if strict_gap is on and a byte came too late. */

    uint8_t tx_buf[MODBUS_RTU_MAX_ADU_SIZE];

    volatile modbus_slave_state_t state;

    volatile uint32_t last_byte_time_us;
    uint32_t t3_5_us;    /**< Inter-frame silence threshold, in microseconds. */
    uint32_t t1_5_us;    /**< Inter-character silence threshold, in microseconds. */
    uint32_t char_time_us; /**< Time one character takes on the wire. */
    int strict_gap;      /**< See modbus_slave_set_strict_gap(). */
    volatile int has_last_byte_time;

    /* Simple diagnostic counters, useful for tests and for runtime health
     * reporting; not required for correctness of the protocol itself. */
    uint32_t stat_frames_received;
    uint32_t stat_frames_ok;
    uint32_t stat_crc_errors;
    uint32_t stat_address_mismatch;
    uint32_t stat_exceptions_sent;
    uint32_t stat_gap_errors;
    uint32_t stat_frames_missed; /**< Replaced by a newer frame before poll() ran. */
} modbus_slave_t;

/**
 * @brief Initialize a slave instance from a configuration.
 *
 * Validates the configuration (non-NULL transport callbacks and regmap,
 * slave address in the valid unicast range 1-247) and computes the
 * Modbus RTU inter-frame/inter-character timing thresholds from
 * baud_rate/bits_per_char.
 *
 * @return MODBUS_SLAVE_OK on success, MODBUS_SLAVE_ERR_INVALID_ARG if any
 *         required field is missing or out of range.
 */
modbus_slave_status_t modbus_slave_init(modbus_slave_t *inst, const modbus_slave_config_t *config);

/**
 * @brief Discard frames with a silence of more than 1.5 characters between
 * two bytes, as the specification requires. Off after modbus_slave_init().
 *
 * Turn it on only if modbus_slave_on_byte_received() runs within half a
 * character time after each byte, such as from a receive interrupt without
 * a FIFO. A port that delivers bytes late or in groups would lose valid
 * frames. Without it, a frame ends only after 3.5 characters of silence, and
 * the CRC catches damaged ones. Call it before the first byte arrives.
 */
void modbus_slave_set_strict_gap(modbus_slave_t *inst, int enabled);

/**
 * @brief Feed one received byte into the engine (call from a UART RX
 * interrupt handler, or from a polling loop that reads available bytes).
 *
 * May interrupt modbus_slave_poll() at any point. The reverse is not
 * allowed: do not call modbus_slave_poll() from an interrupt that can
 * preempt this function. If the two run on different cores, or in tasks
 * that can preempt each other, guard both calls with the same lock.
 *
 * A byte arriving while the engine is still processing/responding to a
 * previous frame is ignored. The bus is half-duplex, so such a byte is
 * noise, an echo of the slave's own response, or a master that did not
 * wait; accepting it would overwrite the request being executed. Bytes
 * beyond MODBUS_RTU_MAX_ADU_SIZE are dropped and the
 * current frame is marked for discard once silence is detected, matching
 * typical RTU slave behavior of ignoring oversized/corrupt frames.
 *
 * If modbus_slave_poll() was held up and the next frame begins, that frame
 * replaces the whole one still waiting, and stat_frames_missed counts it.
 * This is the only case in which the function computes a CRC.
 */
void modbus_slave_on_byte_received(modbus_slave_t *inst, uint8_t byte);

/**
 * @brief Service the engine's timing-dependent state machine.
 *
 * Must be called regularly (faster than the configured inter-frame
 * silence period) from the main loop or a periodic tick. When a complete
 * frame has been silence-terminated, this function validates the CRC and
 * address, dispatches to the appropriate function-code handler, and (for
 * unicast requests) transmits the response via the transport -- all
 * before returning. Returns immediately (no-op) if no frame is pending.
 */
void modbus_slave_poll(modbus_slave_t *inst);

/**
 * @brief Return the engine's current frame-reception state. Primarily
 * useful for unit tests and diagnostics.
 */
modbus_slave_state_t modbus_slave_get_state(const modbus_slave_t *inst);

#ifdef __cplusplus
}
#endif

#endif /* MODBUS_SLAVE_H */
