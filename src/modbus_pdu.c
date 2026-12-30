/**
 * @file modbus_pdu.c
 * @brief Function-code handlers, shared by the RTU and the TCP front end.
 *
 * Multi-register/multi-coil writes validate every target location before
 * applying any of them, so a rejected write has no partial side effects
 * (see modbus_regmap.c).
 */
#include "modbus_pdu.h"
#include "modbus_slave.h"

#include <string.h>

/* --- Modbus protocol limits (Modbus Application Protocol spec) ------ */
#define MODBUS_MAX_READ_COILS ((uint16_t)2000U)
#define MODBUS_MAX_READ_REGISTERS ((uint16_t)125U)
#define MODBUS_MAX_WRITE_COILS ((uint16_t)1968U)
#define MODBUS_MAX_WRITE_REGISTERS ((uint16_t)123U)

#define MODBUS_COIL_ON_WIRE ((uint16_t)0xFF00U)
#define MODBUS_COIL_OFF_WIRE ((uint16_t)0x0000U)


static uint16_t read_u16_be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void write_u16_be(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)(value & 0xFFU);
}

/** Map a register-map status code to the Modbus exception it represents. */
static modbus_exception_code_t regmap_status_to_exception(modbus_regmap_status_t status)
{
    switch (status)
    {
        case MODBUS_REGMAP_OK:
            return (modbus_exception_code_t)0; /* caller must not use this on OK */
        case MODBUS_REGMAP_ERR_BAD_ADDRESS:
            return MODBUS_EXC_ILLEGAL_DATA_ADDRESS;
        case MODBUS_REGMAP_ERR_READ_ONLY:
            return MODBUS_EXC_ILLEGAL_DATA_ADDRESS;
        case MODBUS_REGMAP_ERR_REJECTED_VALUE:
        default:
            return MODBUS_EXC_ILLEGAL_DATA_VALUE;
    }
}

/* ------------------------------------------------------------------- */
/* Function code handlers. Each returns the PDU length written into tx   */
/* (tx[0] = function code, tx[1..] = data), or 0 and sets *exc on error. */
/* ------------------------------------------------------------------- */

static size_t handle_read_bits(const modbus_coil_block_t *blocks, size_t block_count,
                                const uint8_t *req, size_t req_len,
                                uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t start_addr;
    uint16_t qty;
    uint8_t byte_count;
    modbus_regmap_status_t status;

    if (req_len != 5U) /* func + start(2) + qty(2) */
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    start_addr = read_u16_be(&req[1]);
    qty = read_u16_be(&req[3]);

    if ((qty == 0U) || (qty > MODBUS_MAX_READ_COILS))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    byte_count = (uint8_t)((qty + 7U) / 8U);

    tx[0] = req[0];
    tx[1] = byte_count;
    (void)memset(&tx[2], 0, (size_t)byte_count);

    status = modbus_regmap_read_coils(blocks, block_count, start_addr, qty, &tx[2]);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    return (size_t)2U + (size_t)byte_count;
}

static size_t handle_read_registers(const modbus_register_block_t *blocks, size_t block_count,
                                     const uint8_t *req, size_t req_len,
                                     uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t start_addr;
    uint16_t qty;
    uint16_t values[MODBUS_MAX_READ_REGISTERS];
    modbus_regmap_status_t status;
    uint16_t i;

    if (req_len != 5U)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    start_addr = read_u16_be(&req[1]);
    qty = read_u16_be(&req[3]);

    if ((qty == 0U) || (qty > MODBUS_MAX_READ_REGISTERS))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    status = modbus_regmap_read_registers(blocks, block_count, start_addr, qty, values);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    tx[0] = req[0];
    tx[1] = (uint8_t)(qty * 2U);
    for (i = 0U; i < qty; i++)
    {
        write_u16_be(&tx[2U + ((size_t)i * 2U)], values[i]);
    }

    return (size_t)2U + ((size_t)qty * 2U);
}

static size_t handle_write_single_coil(const modbus_coil_block_t *blocks, size_t block_count,
                                        const uint8_t *req, size_t req_len,
                                        uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t addr;
    uint16_t wire_value;
    uint8_t bit_value;
    modbus_regmap_status_t status;

    if (req_len != 5U) /* func + addr(2) + value(2) */
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    addr = read_u16_be(&req[1]);
    wire_value = read_u16_be(&req[3]);

    if (wire_value == MODBUS_COIL_ON_WIRE)
    {
        bit_value = 1U;
    }
    else if (wire_value == MODBUS_COIL_OFF_WIRE)
    {
        bit_value = 0U;
    }
    else
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    status = modbus_regmap_write_coil(blocks, block_count, addr, bit_value);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    /* Success response echoes the request PDU verbatim. */
    (void)memcpy(tx, req, req_len);
    return req_len;
}

static size_t handle_write_single_register(const modbus_register_block_t *blocks, size_t block_count,
                                            const uint8_t *req, size_t req_len,
                                            uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t addr;
    uint16_t value;
    modbus_regmap_status_t status;

    if (req_len != 5U)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    addr = read_u16_be(&req[1]);
    value = read_u16_be(&req[3]);

    status = modbus_regmap_write_register(blocks, block_count, addr, value);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    (void)memcpy(tx, req, req_len);
    return req_len;
}

static size_t handle_write_multiple_coils(const modbus_coil_block_t *blocks, size_t block_count,
                                           const uint8_t *req, size_t req_len,
                                           uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t start_addr;
    uint16_t qty;
    uint8_t byte_count;
    modbus_regmap_status_t status;

    if (req_len < 6U) /* func + start(2) + qty(2) + bytecount(1) */
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    start_addr = read_u16_be(&req[1]);
    qty = read_u16_be(&req[3]);
    byte_count = req[5];

    if ((qty == 0U) || (qty > MODBUS_MAX_WRITE_COILS))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }
    if ((uint16_t)byte_count != (uint16_t)((qty + 7U) / 8U))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }
    if (req_len != (size_t)6U + (size_t)byte_count)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    status = modbus_regmap_write_coils(blocks, block_count, start_addr, qty, &req[6]);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    tx[0] = req[0];
    write_u16_be(&tx[1], start_addr);
    write_u16_be(&tx[3], qty);
    return 5U;
}

static size_t handle_write_multiple_registers(const modbus_register_block_t *blocks, size_t block_count,
                                               const uint8_t *req, size_t req_len,
                                               uint8_t *tx, modbus_exception_code_t *exc)
{
    uint16_t start_addr;
    uint16_t qty;
    uint8_t byte_count;
    uint16_t values[MODBUS_MAX_WRITE_REGISTERS];
    uint16_t i;
    modbus_regmap_status_t status;

    if (req_len < 6U)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    start_addr = read_u16_be(&req[1]);
    qty = read_u16_be(&req[3]);
    byte_count = req[5];

    if ((qty == 0U) || (qty > MODBUS_MAX_WRITE_REGISTERS))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }
    if ((uint16_t)byte_count != (uint16_t)(qty * 2U))
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }
    if (req_len != (size_t)6U + (size_t)byte_count)
    {
        *exc = MODBUS_EXC_ILLEGAL_DATA_VALUE;
        return 0U;
    }

    for (i = 0U; i < qty; i++)
    {
        values[i] = read_u16_be(&req[6U + ((size_t)i * 2U)]);
    }

    /* qty is at least 1 here, so the loop above has filled the values that are read. */
    /* cppcheck-suppress uninitvar */
    status = modbus_regmap_write_registers(blocks, block_count, start_addr, qty, values);
    if (status != MODBUS_REGMAP_OK)
    {
        *exc = regmap_status_to_exception(status);
        return 0U;
    }

    tx[0] = req[0];
    write_u16_be(&tx[1], start_addr);
    write_u16_be(&tx[3], qty);
    return 5U;
}

size_t modbus_pdu_dispatch(const modbus_regmap_t *regmap, const uint8_t *req, size_t req_len, uint8_t *tx)
{
    uint8_t function_code = req[0];
    modbus_exception_code_t exc = MODBUS_EXC_SLAVE_DEVICE_FAILURE;
    size_t resp_len = 0U;

    switch ((modbus_function_code_t)function_code)
    {
        case MODBUS_FC_READ_COILS:
            resp_len = handle_read_bits(regmap->coils, regmap->coil_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_READ_DISCRETE_INPUTS:
            resp_len = handle_read_bits(regmap->discrete_inputs, regmap->discrete_input_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_READ_HOLDING_REGISTERS:
            resp_len = handle_read_registers(regmap->holding_regs, regmap->holding_reg_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_READ_INPUT_REGISTERS:
            resp_len = handle_read_registers(regmap->input_regs, regmap->input_reg_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_WRITE_SINGLE_COIL:
            resp_len = handle_write_single_coil(regmap->coils, regmap->coil_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_WRITE_SINGLE_REGISTER:
            resp_len = handle_write_single_register(regmap->holding_regs, regmap->holding_reg_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_WRITE_MULTIPLE_COILS:
            resp_len = handle_write_multiple_coils(regmap->coils, regmap->coil_block_count, req, req_len, tx, &exc);
            break;
        case MODBUS_FC_WRITE_MULTIPLE_REGISTERS:
            resp_len = handle_write_multiple_registers(regmap->holding_regs, regmap->holding_reg_block_count, req, req_len, tx, &exc);
            break;
        default:
            exc = MODBUS_EXC_ILLEGAL_FUNCTION;
            resp_len = 0U;
            break;
    }

    if (resp_len == 0U)
    {
        tx[0] = (uint8_t)(function_code | 0x80U);
        tx[1] = (uint8_t)exc;
        resp_len = 2U;
    }

    return resp_len;
}
