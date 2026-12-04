/**
 * @file modbus_regmap.c
 * @brief Static register/coil map implementation.
 */
#include "modbus_regmap.h"

/** Defensive upper bound on blocks scanned per lookup (bounded loops). */
#define MODBUS_REGMAP_MAX_BLOCKS ((size_t)256U)

static const modbus_register_block_t *find_reg_block(const modbus_register_block_t *blocks,
                                                       size_t block_count,
                                                       uint16_t address)
{
    size_t i;
    size_t limit = (block_count > MODBUS_REGMAP_MAX_BLOCKS) ? MODBUS_REGMAP_MAX_BLOCKS : block_count;

    if (blocks == NULL)
    {
        return NULL;
    }

    for (i = 0U; i < limit; i++)
    {
        const modbus_register_block_t *b = &blocks[i];
        uint32_t end = (uint32_t)b->start_address + (uint32_t)b->count; /* exclusive */

        if (((uint32_t)address >= (uint32_t)b->start_address) && ((uint32_t)address < end))
        {
            return b;
        }
    }

    return NULL;
}

static const modbus_coil_block_t *find_coil_block(const modbus_coil_block_t *blocks,
                                                   size_t block_count,
                                                   uint16_t address)
{
    size_t i;
    size_t limit = (block_count > MODBUS_REGMAP_MAX_BLOCKS) ? MODBUS_REGMAP_MAX_BLOCKS : block_count;

    if (blocks == NULL)
    {
        return NULL;
    }

    for (i = 0U; i < limit; i++)
    {
        const modbus_coil_block_t *b = &blocks[i];
        uint32_t end = (uint32_t)b->start_address + (uint32_t)b->count;

        if (((uint32_t)address >= (uint32_t)b->start_address) && ((uint32_t)address < end))
        {
            return b;
        }
    }

    return NULL;
}

/* ------------------------------------------------------------------- */
/* Registers                                                            */
/* ------------------------------------------------------------------- */

modbus_regmap_status_t modbus_regmap_read_registers(const modbus_register_block_t *blocks,
                                                     size_t block_count,
                                                     uint16_t address,
                                                     uint16_t count,
                                                     uint16_t *out)
{
    uint16_t i;

    if ((out == NULL) || (count == 0U))
    {
        return MODBUS_REGMAP_ERR_BAD_ADDRESS;
    }

    for (i = 0U; i < count; i++)
    {
        uint32_t cur_addr = (uint32_t)address + (uint32_t)i;
        const modbus_register_block_t *b;

        if (cur_addr > 0xFFFFU)
        {
            return MODBUS_REGMAP_ERR_BAD_ADDRESS;
        }

        b = find_reg_block(blocks, block_count, (uint16_t)cur_addr);
        if (b == NULL)
        {
            return MODBUS_REGMAP_ERR_BAD_ADDRESS;
        }

        out[i] = b->storage[cur_addr - b->start_address];
    }

    return MODBUS_REGMAP_OK;
}

modbus_regmap_status_t modbus_regmap_write_register(const modbus_register_block_t *blocks,
                                                      size_t block_count,
                                                      uint16_t address,
                                                      uint16_t value)
{
    const modbus_register_block_t *b = find_reg_block(blocks, block_count, address);
    uint16_t index;
    uint16_t old_value;

    if (b == NULL)
    {
        return MODBUS_REGMAP_ERR_BAD_ADDRESS;
    }
    if (b->read_only != 0U)
    {
        return MODBUS_REGMAP_ERR_READ_ONLY;
    }
    if ((b->validate != NULL) && (b->validate(b->user_ctx, address, value) != 0))
    {
        return MODBUS_REGMAP_ERR_REJECTED_VALUE;
    }

    index = (uint16_t)(address - b->start_address);
    old_value = b->storage[index];
    b->storage[index] = value;

    if (b->on_change != NULL)
    {
        b->on_change(b->user_ctx, address, old_value, value);
    }

    return MODBUS_REGMAP_OK;
}

modbus_regmap_status_t modbus_regmap_write_registers(const modbus_register_block_t *blocks,
                                                      size_t block_count,
                                                      uint16_t address,
                                                      uint16_t count,
                                                      const uint16_t *values)
{
    uint16_t i;
    modbus_regmap_status_t status;

    if ((values == NULL) || (count == 0U))
    {
        return MODBUS_REGMAP_ERR_BAD_ADDRESS;
    }

    /* Validation pass: every target register must exist, be writable, and
     * accept its candidate value before anything is mutated, so that a
     * rejected multi-register write has no partial side effects. */
    for (i = 0U; i < count; i++)
    {
        uint32_t cur_addr = (uint32_t)address + (uint32_t)i;
        const modbus_register_block_t *b;

        if (cur_addr > 0xFFFFU)
        {
            return MODBUS_REGMAP_ERR_BAD_ADDRESS;
        }

        b = find_reg_block(blocks, block_count, (uint16_t)cur_addr);
        if (b == NULL)
        {
            return MODBUS_REGMAP_ERR_BAD_ADDRESS;
        }
        if (b->read_only != 0U)
        {
            return MODBUS_REGMAP_ERR_READ_ONLY;
        }
        if ((b->validate != NULL) && (b->validate(b->user_ctx, (uint16_t)cur_addr, values[i]) != 0))
        {
            return MODBUS_REGMAP_ERR_REJECTED_VALUE;
        }
    }

    /* Apply pass. */
    for (i = 0U; i < count; i++)
    {
        uint16_t cur_addr = (uint16_t)(address + i);

        status = modbus_regmap_write_register(blocks, block_count, cur_addr, values[i]);
        if (status != MODBUS_REGMAP_OK)
        {
            /* Unreachable in practice since the validation pass above
             * already confirmed every write would succeed; kept as a
             * defensive guard rather than an assert, per MISRA spirit. */
            return status;
        }
    }

    return MODBUS_REGMAP_OK;
}

/* ------------------------------------------------------------------- */
/* Coils                                                                */
/* ------------------------------------------------------------------- */

modbus_regmap_status_t modbus_regmap_read_coil(const modbus_coil_block_t *blocks,
                                                size_t block_count,
                                                uint16_t address,
                                                uint8_t *out)
{
    const modbus_coil_block_t *b = find_coil_block(blocks, block_count, address);
    uint16_t bit_index;

    if ((b == NULL) || (out == NULL))
    {
        return MODBUS_REGMAP_ERR_BAD_ADDRESS;
    }

    bit_index = (uint16_t)(address - b->start_address);
    *out = (uint8_t)((b->storage[bit_index / 8U] >> (bit_index % 8U)) & 0x01U);

    return MODBUS_REGMAP_OK;
}

modbus_regmap_status_t modbus_regmap_read_coils(const modbus_coil_block_t *blocks,
                                                 size_t block_count,
                                                 uint16_t address,
                                                 uint16_t count,
                                                 uint8_t *out)
{
    uint16_t i;

    if ((out == NULL) || (count == 0U))
    {
        return MODBUS_REGMAP_ERR_BAD_ADDRESS;
    }

    for (i = 0U; i < count; i++)
    {
        uint32_t cur_addr = (uint32_t)address + (uint32_t)i;
        uint8_t bit;
        modbus_regmap_status_t status;

        if (cur_addr > 0xFFFFU)
        {
            return MODBUS_REGMAP_ERR_BAD_ADDRESS;
        }

        status = modbus_regmap_read_coil(blocks, block_count, (uint16_t)cur_addr, &bit);
        if (status != MODBUS_REGMAP_OK)
        {
            return status;
        }

        if (bit != 0U)
        {
            out[i / 8U] = (uint8_t)(out[i / 8U] | (uint8_t)(1U << (i % 8U)));
        }
        else
        {
            out[i / 8U] = (uint8_t)(out[i / 8U] & (uint8_t)(~(1U << (i % 8U))));
        }
    }

    return MODBUS_REGMAP_OK;
}

modbus_regmap_status_t modbus_regmap_write_coil(const modbus_coil_block_t *blocks,
                                                 size_t block_count,
                                                 uint16_t address,
                                                 uint8_t value)
{
    const modbus_coil_block_t *b = find_coil_block(blocks, block_count, address);
    uint16_t bit_index;
    uint8_t old_bit;
    uint8_t new_bit = (value != 0U) ? 1U : 0U;

    if (b == NULL)
    {
        return MODBUS_REGMAP_ERR_BAD_ADDRESS;
    }
    if (b->read_only != 0U)
    {
        return MODBUS_REGMAP_ERR_READ_ONLY;
    }
    if ((b->validate != NULL) && (b->validate(b->user_ctx, address, new_bit) != 0))
    {
        return MODBUS_REGMAP_ERR_REJECTED_VALUE;
    }

    bit_index = (uint16_t)(address - b->start_address);
    old_bit = (uint8_t)((b->storage[bit_index / 8U] >> (bit_index % 8U)) & 0x01U);

    if (new_bit != 0U)
    {
        b->storage[bit_index / 8U] = (uint8_t)(b->storage[bit_index / 8U] | (uint8_t)(1U << (bit_index % 8U)));
    }
    else
    {
        b->storage[bit_index / 8U] = (uint8_t)(b->storage[bit_index / 8U] & (uint8_t)(~(1U << (bit_index % 8U))));
    }

    if (b->on_change != NULL)
    {
        b->on_change(b->user_ctx, address, old_bit, new_bit);
    }

    return MODBUS_REGMAP_OK;
}

modbus_regmap_status_t modbus_regmap_write_coils(const modbus_coil_block_t *blocks,
                                                  size_t block_count,
                                                  uint16_t address,
                                                  uint16_t count,
                                                  const uint8_t *packed_values)
{
    uint16_t i;
    modbus_regmap_status_t status;

    if ((packed_values == NULL) || (count == 0U))
    {
        return MODBUS_REGMAP_ERR_BAD_ADDRESS;
    }

    /* Validation pass (see rationale in modbus_regmap_write_registers). */
    for (i = 0U; i < count; i++)
    {
        uint32_t cur_addr = (uint32_t)address + (uint32_t)i;
        const modbus_coil_block_t *b;
        uint8_t bit;

        if (cur_addr > 0xFFFFU)
        {
            return MODBUS_REGMAP_ERR_BAD_ADDRESS;
        }

        b = find_coil_block(blocks, block_count, (uint16_t)cur_addr);
        if (b == NULL)
        {
            return MODBUS_REGMAP_ERR_BAD_ADDRESS;
        }
        if (b->read_only != 0U)
        {
            return MODBUS_REGMAP_ERR_READ_ONLY;
        }

        bit = (uint8_t)((packed_values[i / 8U] >> (i % 8U)) & 0x01U);
        if ((b->validate != NULL) && (b->validate(b->user_ctx, (uint16_t)cur_addr, bit) != 0))
        {
            return MODBUS_REGMAP_ERR_REJECTED_VALUE;
        }
    }

    /* Apply pass. */
    for (i = 0U; i < count; i++)
    {
        uint16_t cur_addr = (uint16_t)(address + i);
        uint8_t bit = (uint8_t)((packed_values[i / 8U] >> (i % 8U)) & 0x01U);

        status = modbus_regmap_write_coil(blocks, block_count, cur_addr, bit);
        if (status != MODBUS_REGMAP_OK)
        {
            return status;
        }
    }

    return MODBUS_REGMAP_OK;
}
