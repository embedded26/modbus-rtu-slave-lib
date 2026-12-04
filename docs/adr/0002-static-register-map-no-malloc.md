# ADR-0002: Static, no-malloc register/coil map

## Status
Accepted

## Context
This library targets bare-metal and resource-constrained embedded
systems, many of which either have no heap at all, or treat dynamic
allocation as forbidden by internal coding standards (consistent with
the spirit of MISRA C, which this project follows informally). A
register map nonetheless needs to describe an arbitrary, per-application
set of address ranges, storage locations, and optional callbacks.

## Decision
`modbus_regmap_t` holds only pointers to application-owned,
typically-`static` arrays of `modbus_register_block_t` /
`modbus_coil_block_t` descriptors, each of which in turn points at
application-owned storage. The library itself never calls `malloc`,
`calloc`, `realloc`, or `free` anywhere in `src/` or `include/`, and
every loop that walks these arrays is bounded by the caller-supplied
block count (itself bounded defensively by
`MODBUS_REGMAP_MAX_BLOCKS` in `modbus_regmap.c`).

## Consequences
- An application declares its entire data model at compile time as
  `static const` tables (see `examples/pty_demo/demo_device.c`), so
  its RAM footprint is fully knowable from the linker map, with no
  runtime allocation failures to handle.
- Looking up a block is a bounded linear scan rather than a hash table
  or tree, which is the right trade-off for the small number of blocks
  (typically single digits to low tens) a real device exposes --
  simpler, more predictable worst-case timing, and zero extra code
  size for a generic associative-container implementation.
- A request spanning a genuine gap between two non-contiguous blocks
  correctly fails with `ILLEGAL_DATA_ADDRESS`, matching how a real
  Modbus device would behave (Modbus itself has no concept of "null"
  registers within a requested range).
- Multi-register/multi-coil writes validate every target location in
  a first pass before mutating anything in a second pass, giving
  atomicity "for free" from the same static, two-pass design, without
  needing a transaction log or any additional memory.
- The trade-off is that the register map's shape is fixed at compile
  time; there is no API to add or remove blocks at runtime. For this
  library's target audience (firmware with a fixed register map baked
  in at build time), that is a feature, not a limitation.
