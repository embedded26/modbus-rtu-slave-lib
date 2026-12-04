/**
 * @file modbus_transport.h
 * @brief Transport and timing abstraction for the Modbus RTU slave engine.
 *
 * The core protocol engine (modbus_slave.c) never touches a UART register,
 * a system tick, or any other hardware peripheral directly. Instead, the
 * application supplies a @ref modbus_transport_t vtable of function
 * pointers that the engine calls to send bytes and to read elapsed time.
 * This is what makes the library portable to any microcontroller, RTOS, or
 * host OS: porting consists solely of implementing this interface (see
 * docs/porting-guide.md).
 *
 * Design notes:
 *  - No function pointer may block indefinitely; `transmit` is expected to
 *    either block briefly for a UART FIFO or return having queued the
 *    bytes for interrupt/DMA-driven transmission.
 *  - `get_time_us` must be monotonic and must not wrap within the time
 *    scale of a single Modbus frame (a few milliseconds); a free-running
 *    32-bit microsecond timer is sufficient for that purpose even though
 *    it wraps roughly every 71 minutes, because only differences between
 *    nearby samples are ever computed (unsigned wraparound subtraction is
 *    well-defined and correct for sub-71-minute elapsed times).
 */
#ifndef MODBUS_TRANSPORT_H
#define MODBUS_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Transport vtable supplied by the application/port.
 *
 * All members are mandatory (the engine does not NULL-check them at call
 * time in release builds, for determinism and to avoid branch-heavy hot
 * paths); modbus_slave_init() validates that none are NULL at startup and
 * returns an error otherwise.
 */
typedef struct modbus_transport_s
{
    /**
     * @brief Transmit @p len bytes starting at @p data.
     *
     * Must transmit the bytes in order with no gaps that would be
     * interpreted by another device as an inter-frame silence. May be
     * implemented as a blocking write, or as a non-blocking kick-off of a
     * DMA/interrupt-driven transmission; in the latter case the transport
     * is responsible for serializing back-to-back calls correctly (the
     * engine only ever has one frame in flight at a time, so no
     * additional synchronization is required).
     *
     * @param ctx   Opaque context pointer (see @ref ctx).
     * @param data  Bytes to transmit.
     * @param len   Number of bytes to transmit.
     * @return 0 on success, non-zero on failure.
     */
    int (*transmit)(void *ctx, const uint8_t *data, size_t len);

    /**
     * @brief Return a free-running monotonic microsecond counter.
     *
     * Used by the engine to detect the Modbus RTU 3.5-character
     * inter-frame silence period without relying on any OS/RTOS specific
     * delay or timer API.
     *
     * @param ctx   Opaque context pointer (see @ref ctx).
     * @return uint32_t Current time in microseconds (wraps at 2^32 us).
     */
    uint32_t (*get_time_us)(void *ctx);

    /**
     * @brief Opaque, port-defined context pointer passed back to every
     * callback (e.g. a pointer to a UART handle struct). May be NULL if
     * the port does not need per-instance state.
     */
    void *ctx;
} modbus_transport_t;

#ifdef __cplusplus
}
#endif

#endif /* MODBUS_TRANSPORT_H */
