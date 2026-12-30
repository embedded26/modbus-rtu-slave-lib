/**
 * @file demo_map.h
 * @brief A simulated device: a temperature/humidity sensor with two relay
 * outputs and one door sensor. The RTU demo and the TCP demo both serve it.
 *
 * Register map:
 *   Input Registers (FC 0x04, read-only):
 *     addr 0: temperature, signed deci-degrees Celsius (e.g. 235 = 23.5C)
 *     addr 1: humidity, deci-percent relative humidity (e.g. 512 = 51.2%)
 *   Holding Registers (FC 0x03/0x06/0x10, read-write):
 *     addr 0: temperature setpoint, deci-degrees Celsius, range [0, 500]
 *     addr 1: fan speed percent, range [0, 100]
 *   Coils (FC 0x01/0x05/0x0F, read-write):
 *     addr 0: relay 1 (heater)
 *     addr 1: relay 2 (cooler)
 *   Discrete Inputs (FC 0x02, read-only):
 *     addr 0: door sensor (0 = closed, 1 = open)
 */
#ifndef DEMO_MAP_H
#define DEMO_MAP_H

#include "modbus_regmap.h"

extern const modbus_regmap_t demo_map;

/** Set the registers to their default values. */
void demo_map_init(void);

/** Update the simulated sensor readings. */
void demo_map_simulate(double t_seconds);

#endif /* DEMO_MAP_H */
