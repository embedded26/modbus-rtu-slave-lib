/**
 * @file demo_map.c
 * @brief Register map of the simulated device, see demo_map.h.
 */
#include "demo_map.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* --- Register/coil storage -------------------------------------------- */

static uint16_t input_storage[2];   /* temperature, humidity */
static uint16_t holding_storage[2]; /* setpoint, fan speed */
static uint8_t coil_storage[1];     /* relay1 (bit0), relay2 (bit1) */
static uint8_t discrete_storage[1]; /* door sensor (bit0) */

/* --- Application-side validation / change-notification hooks ---------- */

static int validate_setpoint(void *user_ctx, uint16_t address, uint16_t new_value)
{
    (void)user_ctx;
    (void)address;
    return (new_value > 500U) ? 1 : 0; /* reject above 50.0C */
}

static int validate_fan_speed(void *user_ctx, uint16_t address, uint16_t new_value)
{
    (void)user_ctx;
    (void)address;
    return (new_value > 100U) ? 1 : 0; /* reject above 100% */
}

static void on_holding_changed(void *user_ctx, uint16_t address, uint16_t old_value, uint16_t new_value)
{
    (void)user_ctx;
    fprintf(stderr, "[device] holding register %u changed: %u -> %u\n",
            (unsigned)address, (unsigned)old_value, (unsigned)new_value);
}

static void on_relay_changed(void *user_ctx, uint16_t address, uint8_t old_value, uint8_t new_value)
{
    (void)user_ctx;
    fprintf(stderr, "[device] relay %u changed: %u -> %u\n",
            (unsigned)address, (unsigned)old_value, (unsigned)new_value);
}

static modbus_register_block_t input_blocks[] = {
    {0U, 2U, input_storage, 1U, NULL, NULL, NULL}
};

static modbus_register_block_t holding_blocks[] = {
    {0U, 1U, &holding_storage[0], 0U, validate_setpoint, on_holding_changed, NULL},
    {1U, 1U, &holding_storage[1], 0U, validate_fan_speed, on_holding_changed, NULL}
};

static modbus_coil_block_t coil_blocks[] = {
    {0U, 2U, coil_storage, 0U, NULL, on_relay_changed, NULL}
};

static modbus_coil_block_t discrete_blocks[] = {
    {0U, 1U, discrete_storage, 1U, NULL, NULL, NULL}
};

const modbus_regmap_t demo_map = {
    holding_blocks, 2U,
    input_blocks, 1U,
    coil_blocks, 1U,
    discrete_blocks, 1U
};

void demo_map_simulate(double t_seconds)
{
    double temp;
    double humidity;

    /* Deterministic, dependency-free "sensor" model: slow sine waves. */
    temp = 22.0 + (4.0 * sin(t_seconds / 10.0));
    humidity = 50.0 + (10.0 * sin(t_seconds / 17.0));

    input_storage[0] = (uint16_t)(int16_t)(temp * 10.0);
    input_storage[1] = (uint16_t)(humidity * 10.0);
}

void demo_map_init(void)
{
    memset(input_storage, 0, sizeof(input_storage));
    memset(coil_storage, 0, sizeof(coil_storage));
    memset(discrete_storage, 0, sizeof(discrete_storage));

    holding_storage[0] = 220U; /* default setpoint 22.0C */
    holding_storage[1] = 40U;  /* default fan speed 40% */
}
