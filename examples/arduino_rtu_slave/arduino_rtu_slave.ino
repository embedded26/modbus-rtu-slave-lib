/*
 * Modbus RTU slave on an Arduino.
 *
 * Serial line: 19200 baud, 8 data bits, no parity, 1 stop bit, slave address 1.
 *   Boards with one serial port (Uno, Nano): Serial, which is also the USB port.
 *     You can test it over USB, without any other hardware.
 *   Boards with a second port (Mega, ESP32 and others): Serial1. On an ESP32 you can choose the
 *     pins: Serial1.begin(BAUD, SERIAL_8N1, rxPin, txPin).
 *   RS-485: connect DE and /RE of the transceiver to pin 2, or pin 4 on an ESP32.
 *     Without a transceiver, leave the pin free.
 *
 * Holding register 0: seconds between two blinks, 1 to 60. The slave refuses other values.
 * Input register 0:   the value of analogue input A0.
 * Coil 0:             the LED. 0 is off, 1 blinks.
 */
#include <modbus_slave.h>

#if defined(SERIAL_PORT_HARDWARE_OPEN)
#define BUS SERIAL_PORT_HARDWARE_OPEN
#elif defined(ARDUINO_ARCH_ESP32)
#define BUS Serial1
#else
#define BUS Serial
#endif

#if defined(ARDUINO_ARCH_ESP32)
static const uint8_t DRIVER_ENABLE_PIN = 4; /* pin 2 is the LED on many ESP32 boards */
#else
static const uint8_t DRIVER_ENABLE_PIN = 2;
#endif

#ifndef LED_BUILTIN
#define LED_BUILTIN 13
#endif

static const uint32_t BAUD = 19200;

static uint16_t blinkSeconds = 1;
static uint16_t analogValue = 0;
static uint8_t ledOn = 0;

static int checkBlinkSeconds(void *, uint16_t, uint16_t value)
{
  return (value >= 1 && value <= 60) ? 0 : 1;
}

/* first address, count, storage, read-only, check before a write, call after a write, context */
static const modbus_register_block_t holding[] = {{0, 1, &blinkSeconds, 0, checkBlinkSeconds, NULL, NULL}};
static const modbus_register_block_t input[] = {{0, 1, &analogValue, 1, NULL, NULL, NULL}};
static const modbus_coil_block_t coils[] = {{0, 1, &ledOn, 0, NULL, NULL, NULL}};
static const modbus_regmap_t registerMap = {holding, 1, input, 1, coils, 1, NULL, 0};

static modbus_slave_t slave;

static int sendBytes(void *, const uint8_t *data, size_t length)
{
  digitalWrite(DRIVER_ENABLE_PIN, HIGH);
  BUS.write(data, length);
  BUS.flush(); /* wait until the last bit has left */
  digitalWrite(DRIVER_ENABLE_PIN, LOW);
  return 0;
}

static uint32_t microseconds(void *)
{
  return micros();
}

void setup()
{
  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(DRIVER_ENABLE_PIN, OUTPUT);
  digitalWrite(DRIVER_ENABLE_PIN, LOW);
  BUS.begin(BAUD);

  modbus_slave_config_t config = {};
  config.slave_address = 1;
  config.regmap = &registerMap;
  config.transport.transmit = sendBytes;
  config.transport.get_time_us = microseconds;
  config.baud_rate = BAUD;
  config.bits_per_char = 10;
  modbus_slave_init(&slave, &config);
}

void loop()
{
  analogValue = analogRead(A0);
  digitalWrite(LED_BUILTIN, (ledOn && (millis() / (blinkSeconds * 500UL)) % 2) ? HIGH : LOW);

  while (BUS.available() > 0)
  {
    modbus_slave_on_byte_received(&slave, (uint8_t)BUS.read());
  }
  modbus_slave_poll(&slave); /* keep loop() short: no delay() */
}
