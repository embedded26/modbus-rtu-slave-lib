/**
 * @file mock_transport.c
 * @brief Implementation of the deterministic test transport.
 */
#include "mock_transport.h"

#include <string.h>

static int mock_transmit(void *ctx, const uint8_t *data, size_t len)
{
    mock_transport_state_t *state = (mock_transport_state_t *)ctx;

    if (state->interrupt_during_transmit != NULL)
    {
        void (*interrupt)(void) = state->interrupt_during_transmit;

        state->interrupt_during_transmit = NULL;
        interrupt();
    }

    if (state->force_transmit_failure)
    {
        return -1;
    }

    if (len > MOCK_TRANSPORT_TX_CAPACITY)
    {
        len = MOCK_TRANSPORT_TX_CAPACITY;
    }

    (void)memcpy(state->tx_buf, data, len);
    state->tx_len = len;
    state->tx_call_count++;

    return 0;
}

static uint32_t mock_get_time_us(void *ctx)
{
    mock_transport_state_t *state = (mock_transport_state_t *)ctx;

    uint32_t sampled = state->fake_time_us;

    if (state->interrupt_after_time_read != NULL)
    {
        void (*interrupt)(void) = state->interrupt_after_time_read;

        state->interrupt_after_time_read = NULL; /* the interrupt reads the time too */
        interrupt();
    }

    return sampled;
}

void mock_transport_reset(mock_transport_state_t *state)
{
    (void)memset(state, 0, sizeof(*state));
}

void mock_transport_advance_us(mock_transport_state_t *state, uint32_t delta_us)
{
    state->fake_time_us += delta_us;
}

modbus_transport_t mock_transport_make(mock_transport_state_t *state)
{
    modbus_transport_t t;

    t.transmit = mock_transmit;
    t.get_time_us = mock_get_time_us;
    t.ctx = state;

    return t;
}
