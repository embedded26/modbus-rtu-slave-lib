# Security Policy

## Reporting a vulnerability

If you find a security issue in this library (for example, a crafted
Modbus RTU frame that causes a buffer overrun, an infinite loop, or
undefined behavior), please open a private report via GitHub's "Report a
vulnerability" flow on this repository's Security tab rather than a
public issue. Include:

- The frame bytes (or a minimal C reproduction) that trigger the issue.
- The affected function(s) in `src/`.
- Your compiler/target, if the issue is platform-specific.

This is a personal portfolio project maintained by one person; please
allow a reasonable amount of time for a response.

## Scope and known limitations

Modbus RTU, as a protocol, has **no built-in authentication, authorization,
or encryption**. Any device on the same RS-485 bus (or any process that
can write to the serial port a production system uses) can issue reads
and writes to every register this library exposes. This is inherent to
the Modbus protocol itself, not a defect in this implementation -- see
`docs/security.md` for a full discussion and the mitigations that are the
integrator's responsibility (physical bus security, gateway-level access
control, register-level validation hooks, etc.).

This library's own responsibility, which it takes seriously, is:

- Never to read or write memory outside the bounds of a validated
  request, regardless of how malformed or adversarial the input frame is.
- Never to allocate memory, recurse, or loop unboundedly based on
  attacker-controlled input.
- To reject (via Modbus exception codes) any request that is
  structurally invalid, rather than guessing at the sender's intent.

## Supported versions

Only the latest commit on the `main` branch is supported; this is a
reference library, not a versioned product with a long-term support
policy.
