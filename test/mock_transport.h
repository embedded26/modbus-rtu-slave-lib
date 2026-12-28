/**
 * @file mock_transport.h
 * @brief Deterministic, in-memory test transport (NOT for production use).
 *
 * This transport exists purely to drive the unit test suite. It captures
 * transmitted bytes into a buffer the test can inspect, and exposes a
 * software-controlled fake clock (modbus_mock_transport_advance_us) so
 * that tests can deterministically trigger (or deliberately avoid
 * triggering) the Modbus RTU 3.5-character inter-frame silence timeout
 * without relying on real wall-clock sleeps, keeping the suite fast and
 * non-flaky.
 */
#ifndef MOCK_TRANSPORT_H
#define MOCK_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>

#include "modbus_transport.h"

#define MOCK_TRANSPORT_TX_CAPACITY 256U

typedef struct mock_transport_state_s
{
    uint32_t fake_time_us;
    uint8_t tx_buf[MOCK_TRANSPORT_TX_CAPACITY];
    size_t tx_len;
    int tx_call_count;
    int force_transmit_failure;

    /* Stand-ins for a UART interrupt: called once, from inside the engine's
     * next get_time_us() (after the time was sampled) or transmit(). */
    void (*interrupt_after_time_read)(void);
    void (*interrupt_during_transmit)(void);
} mock_transport_state_t;

void mock_transport_reset(mock_transport_state_t *state);
void mock_transport_advance_us(mock_transport_state_t *state, uint32_t delta_us);
modbus_transport_t mock_transport_make(mock_transport_state_t *state);

#endif /* MOCK_TRANSPORT_H */
