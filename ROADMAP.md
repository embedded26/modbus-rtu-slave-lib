# Roadmap

The library stays small: a Modbus slave in plain C, without dynamic memory. The order below can change with
what users ask for. There are no dates.

## Next

- Run the examples on a real Nucleo-F446RE with an RS-485 line
  ([#18](https://github.com/embedded26/modbus-rtu-slave-lib/issues/18)).
- A release that can be installed from the Arduino Library Manager and the PlatformIO registry.

## Later

- Examples for more boards, with interrupt reception on AVR and ESP32.
- Less RAM on small chips.
- The remaining serial-line function codes, if someone needs them.

## Not planned

- **A Modbus master.** It is a different problem, and there are good libraries for it.
- **Modbus ASCII.**
- **Sockets or UART drivers inside the library.** They belong to the application, which is why the library
  runs on any chip.

Do you need something that is not here? Please
[open an issue](https://github.com/embedded26/modbus-rtu-slave-lib/issues/new/choose) and describe your device.
