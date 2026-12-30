/**
 * @file modbus_regmap.h
 * @brief Static, no-malloc register/coil map for a Modbus slave, on RTU and TCP.
 *
 * An application describes its data model as a small number of
 * "blocks" (contiguous address ranges), each backed by application-owned
 * static storage (no allocation performed by this library). Blocks may be
 * marked read-only, and may carry optional per-block callbacks invoked by
 * the engine:
 *
 *  - a "validate" callback, invoked before a write is applied, so the
 *    application can range-check or otherwise reject a value (causing the
 *    engine to return a Modbus ILLEGAL_DATA_VALUE exception), and
 *  - a "changed" callback, invoked after a write is applied, so the
 *    application can react to new values (e.g. actuate a relay).
 *
 * Register blocks (holding/input registers) store 16-bit words directly.
 * Coil blocks (coils/discrete inputs) store one bit per coil, packed into
 * bytes exactly as the Modbus wire format packs them (LSB of the first
 * byte is the first coil in the block), so a block's backing storage can
 * be memcpy'd straight into/from a PDU payload.
 */
#ifndef MODBUS_REGMAP_H
#define MODBUS_REGMAP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Result codes returned by register-map accessors. */
typedef enum modbus_regmap_status_e
{
    MODBUS_REGMAP_OK = 0,                 /**< Operation completed. */
    MODBUS_REGMAP_ERR_BAD_ADDRESS = 1,    /**< Address range not mapped. */
    MODBUS_REGMAP_ERR_READ_ONLY = 2,      /**< Write to a read-only block. */
    MODBUS_REGMAP_ERR_REJECTED_VALUE = 3  /**< Application validator rejected the value. */
} modbus_regmap_status_t;

/**
 * @brief Optional per-register write validation hook.
 *
 * @param user_ctx     Application-supplied context pointer from the block.
 * @param address      Absolute Modbus address of the register being written.
 * @param new_value    Candidate value.
 * @return 0 to accept the write, non-zero to reject it (the engine will
 *         respond with a Modbus ILLEGAL_DATA_VALUE exception).
 */
typedef int (*modbus_reg_validate_cb)(void *user_ctx, uint16_t address, uint16_t new_value);

/**
 * @brief Optional per-register change notification hook, invoked after a
 * write has been accepted and applied to storage.
 */
typedef void (*modbus_reg_changed_cb)(void *user_ctx, uint16_t address, uint16_t old_value, uint16_t new_value);

/**
 * @brief Optional per-coil write validation hook. Value is 0 or 1.
 */
typedef int (*modbus_coil_validate_cb)(void *user_ctx, uint16_t address, uint8_t new_value);

/** @brief Optional per-coil change notification hook. */
typedef void (*modbus_coil_changed_cb)(void *user_ctx, uint16_t address, uint8_t old_value, uint8_t new_value);

/**
 * @brief A contiguous block of 16-bit registers (holding or input).
 */
typedef struct modbus_register_block_s
{
    uint16_t start_address;        /**< First Modbus address in this block. */
    uint16_t count;                /**< Number of registers in this block. */
    uint16_t *storage;             /**< Backing storage, >= count elements. */
    uint8_t read_only;             /**< Non-zero: writes always rejected. */
    modbus_reg_validate_cb validate;   /**< Optional, may be NULL. */
    modbus_reg_changed_cb on_change;   /**< Optional, may be NULL. */
    void *user_ctx;                /**< Opaque pointer passed to callbacks. */
} modbus_register_block_t;

/**
 * @brief A contiguous block of single-bit coils (coils or discrete inputs).
 *
 * @p storage must point to at least ceil(count / 8) bytes, bit-packed with
 * bit 0 of byte 0 representing the first coil in the block (matching the
 * Modbus wire encoding for 0x01/0x02/0x0F payloads).
 */
typedef struct modbus_coil_block_s
{
    uint16_t start_address;
    uint16_t count;
    uint8_t *storage;
    uint8_t read_only;
    modbus_coil_validate_cb validate;
    modbus_coil_changed_cb on_change;
    void *user_ctx;
} modbus_coil_block_t;

/**
 * @brief Aggregate register/coil map for one Modbus slave device.
 *
 * The arrays of blocks are owned by the application (typically `static
 * const` tables) and are only referenced, never copied or freed, by this
 * library. Blocks within each array must be sorted by ascending
 * start_address and must not overlap; this is validated defensively by
 * modbus_regmap_find_* at lookup time by simple bounded linear scan
 * (appropriate given the small number of blocks on a typical embedded
 * device; no dynamic structures are used).
 */
typedef struct modbus_regmap_s
{
    const modbus_register_block_t *holding_regs;
    size_t holding_reg_block_count;

    const modbus_register_block_t *input_regs;
    size_t input_reg_block_count;

    const modbus_coil_block_t *coils;
    size_t coil_block_count;

    const modbus_coil_block_t *discrete_inputs;
    size_t discrete_input_block_count;
} modbus_regmap_t;

/* --- Register (16-bit) accessors ----------------------------------- */

/**
 * @brief Read @p count contiguous holding or input registers starting at
 * @p address into @p out, which must hold at least @p count elements.
 *
 * The requested range may span multiple adjacent blocks only if those
 * blocks are perfectly contiguous (end of one == start of next); Modbus
 * itself has no notion of "gaps" within a single request's address range,
 * so a request spanning a gap correctly fails with
 * MODBUS_REGMAP_ERR_BAD_ADDRESS, matching real device behavior.
 */
modbus_regmap_status_t modbus_regmap_read_registers(const modbus_register_block_t *blocks,
                                                     size_t block_count,
                                                     uint16_t address,
                                                     uint16_t count,
                                                     uint16_t *out);

/**
 * @brief Write a single register, running validate/on_change callbacks.
 */
modbus_regmap_status_t modbus_regmap_write_register(const modbus_register_block_t *blocks,
                                                     size_t block_count,
                                                     uint16_t address,
                                                     uint16_t value);

/**
 * @brief Write @p count contiguous registers starting at @p address from
 * @p values. All registers are validated before any are applied, so a
 * multi-register write is atomic: either the whole range is applied, or
 * none of it is.
 */
modbus_regmap_status_t modbus_regmap_write_registers(const modbus_register_block_t *blocks,
                                                      size_t block_count,
                                                      uint16_t address,
                                                      uint16_t count,
                                                      const uint16_t *values);

/* --- Coil (1-bit) accessors ----------------------------------------- */

/** @brief Read a single coil/discrete-input bit (0 or 1) into @p out. */
modbus_regmap_status_t modbus_regmap_read_coil(const modbus_coil_block_t *blocks,
                                                size_t block_count,
                                                uint16_t address,
                                                uint8_t *out);

/**
 * @brief Read @p count contiguous coil bits starting at @p address,
 * packed into @p out in Modbus wire order (bit 0 of out[0] = first coil).
 */
modbus_regmap_status_t modbus_regmap_read_coils(const modbus_coil_block_t *blocks,
                                                 size_t block_count,
                                                 uint16_t address,
                                                 uint16_t count,
                                                 uint8_t *out);

/** @brief Write a single coil (value must be 0 or 1). */
modbus_regmap_status_t modbus_regmap_write_coil(const modbus_coil_block_t *blocks,
                                                 size_t block_count,
                                                 uint16_t address,
                                                 uint8_t value);

/**
 * @brief Write @p count contiguous coil bits starting at @p address from
 * @p packed_values (Modbus wire-packed: bit 0 of byte 0 = first coil).
 * Atomic in the same sense as modbus_regmap_write_registers().
 */
modbus_regmap_status_t modbus_regmap_write_coils(const modbus_coil_block_t *blocks,
                                                  size_t block_count,
                                                  uint16_t address,
                                                  uint16_t count,
                                                  const uint8_t *packed_values);

#ifdef __cplusplus
}
#endif

#endif /* MODBUS_REGMAP_H */
