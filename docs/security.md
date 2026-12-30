# Security

## Modbus has no authentication, authorization, or encryption

This is a protocol-level fact, not a limitation of this library: a
Modbus RTU frame carries no credentials, no session, no signature, and
no confidentiality. **Any** device physically wired to the same RS-485
bus (or logically reachable through a serial-to-network gateway) can
address this slave and read or write every register/coil it exposes,
as long as it knows (or guesses, since the valid range is only 1-247)
the slave address.

Consequences that follow directly from this:

- There is no way for the slave to tell a legitimate master apart from
  a malicious or malfunctioning one at the protocol level.
- A write to any read-write register succeeds if its value passes the
  application's own validation hook -- there is no concept of "who" is
  writing.
- Traffic is plaintext: anyone able to tap the bus (or the
  gateway/converter in front of it) can observe every register value.

Modbus TCP is worse in this respect: every host that can reach the port can do
all of this, from any distance. The protocol variant with TLS and
certificates ("Modbus/TCP Security") is not implemented here.

## What this library does to stay safe anyway

Within the scope of a protocol that offers no security primitives, the
library still guarantees:

- **No out-of-bounds memory access regardless of input.** Every
  address/quantity combination is checked against the application's
  register map before any read or write touches storage (see
  `modbus_regmap.c`); a request for an unmapped range fails cleanly
  with `ILLEGAL_DATA_ADDRESS` instead of reading adjacent memory.
- **No unbounded work from a malicious or malformed frame.** All loops
  are bounded by compile-time constants (`MODBUS_RTU_MAX_ADU_SIZE`,
  the Modbus-defined quantity limits, or a block-count array length),
  so there is no frame that can be crafted to spin the engine
  indefinitely or exhaust memory (there is no heap to exhaust).
- **Fail-closed on ambiguity.** Oversized frames, bad CRCs, and
  address mismatches are discarded outright rather than guessed at;
  structurally-valid-but-incomplete requests get an explicit exception
  rather than being partially executed.
- **Atomic multi-register/multi-coil writes.** A write to several
  registers either fully succeeds or has no effect at all -- see
  [low-level-design.md](low-level-design.md) -- which avoids a
  partially-applied state becoming a safety hazard on its own.
- **Application-controlled write validation.** Every register/coil
  block can carry a `validate` callback invoked before a write is
  applied, so the integrator can enforce range limits, reject writes to
  registers that should only change through a physical control (e.g. a
  safety interlock), or implement any custom policy -- this is the
  library's extension point for anything resembling
  "authorization," since the protocol itself has none.

- **One TCP client cannot use up the library.** Each connection has its own
  fixed buffer, and a header with an impossible length ends the connection.
  How many connections there are, and how long a silent one may stay, is up to
  the application.

## Mitigations that are the integrator's responsibility

Because Modbus cannot authenticate or encrypt on its own, real
security has to be added at a layer this library does not and cannot
control:

- **Physical/network segmentation.** Keep the RS-485 bus (or any
  serial-to-Ethernet gateway exposing it) on an isolated control
  network, not reachable from a corporate LAN or the internet.
- **Never expose the TCP port to the internet**, and do not listen on an
  interface that does not need it. Allow only the addresses of your masters, in
  a firewall or before `modbus_tcp_init()`.
- **Gateway-level access control.** If a protocol gateway bridges this
  slave to Modbus TCP or another network protocol, enforce source
  IP/allow-listing and rate limiting at the gateway, not here.
- **Write policy by register.** Use the `read_only` flag and `validate`
  callbacks on every block that represents something safety-relevant
  (e.g. make actuator setpoints read-only from this interface if they
  should only ever be changed locally).
- **Physical bus security.** RS-485 segments spanning multiple
  cabinets/rooms should be treated as physically accessible to anyone
  with access to those spaces; do not rely on "nobody will plug into
  the bus."
- **Monitoring.** The engine exposes simple diagnostic counters
  (`stat_frames_received`, `stat_crc_errors`, `stat_address_mismatch`,
  `stat_exceptions_sent`) on `modbus_slave_t` that an application can
  surface (e.g. over a separate, authenticated management channel) to
  detect anomalous traffic patterns -- a sudden spike in
  `stat_address_mismatch` or `stat_crc_errors` can indicate bus noise,
  a wiring fault, or a misbehaving/unexpected device.

## Reporting a vulnerability

See [SECURITY.md](../SECURITY.md) at the repository root.
