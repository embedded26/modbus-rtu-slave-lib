# Documentation Index

| Document | Covers |
|---|---|
| [architecture.md](architecture.md) | Module decomposition, context diagram, request/response sequence, failure handling |
| [low-level-design.md](low-level-design.md) | Frame reception state machine, wire format, dispatch pipeline, documented design decisions |
| [api.md](api.md) | Full public API reference for every header in `include/` |
| [porting-guide.md](porting-guide.md) | Step-by-step: what a new MCU/platform port must implement, for RTU and for TCP |
| [testing.md](testing.md) | Test layers, how to run them, what each test file covers, the end-to-end proof over a PTY and TCP |
| [security.md](security.md) | Modbus's lack of protocol-level security, what this library still guarantees, and integrator responsibilities |
| [adr/](adr) | Architecture decision records |
| [releases/](releases) | Release notes: what is new, how to upgrade, known limits |

See the repository root [README.md](../README.md) for a quickstart.
