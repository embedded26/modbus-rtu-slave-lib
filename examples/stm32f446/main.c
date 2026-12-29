/**
 * @file main.c
 * @brief Modbus RTU slave on a Nucleo-F446RE, without vendor libraries.
 *
 * Serial line: USART1, 19200 baud, 8 data bits, even parity, 1 stop bit.
 *   PA9  TX, to DI of an RS-485 transceiver such as the MAX3485
 *   PA10 RX, from RO
 *   PA8  driver enable, to DE and /RE together
 *
 * Register map (slave address 1):
 *   Input registers:   0 seconds since reset, 1 requests answered
 *   Holding registers: 0 setpoint in 0.1 C, 0 to 500; 1 fan speed in percent, 0 to 100
 *   Coils:             0 the green LED (PA5), 1 free
 *   Discrete inputs:   0 the blue button (PC13), 1 while pressed
 *
 * The clocks stay as they are after reset: 16 MHz from the internal oscillator.
 * Its error can reach 1 %, which is fine for 19200 baud.
 */
#include <stddef.h>
#include <stdint.h>

#include "modbus_slave.h"

#define REG(address) (*(volatile uint32_t *)(address))

#define RCC_AHB1ENR   REG(0x40023830U)
#define RCC_APB1ENR   REG(0x40023840U)
#define RCC_APB2ENR   REG(0x40023844U)
#define GPIOA_MODER   REG(0x40020000U)
#define GPIOA_PUPDR   REG(0x4002000CU)
#define GPIOA_BSRR    REG(0x40020018U)
#define GPIOA_AFRH    REG(0x40020024U)
#define GPIOC_IDR     REG(0x40020810U)
#define USART1_SR     REG(0x40011000U)
#define USART1_DR     REG(0x40011004U)
#define USART1_BRR    REG(0x40011008U)
#define USART1_CR1    REG(0x4001100CU)
#define TIM2_CR1      REG(0x40000000U)
#define TIM2_EGR      REG(0x40000014U)
#define TIM2_CNT      REG(0x40000024U)
#define TIM2_PSC      REG(0x40000028U)
#define TIM2_ARR      REG(0x4000002CU)
#define NVIC_ISER1    REG(0xE000E104U)

#define USART_SR_PE    (1U << 0)
#define USART_SR_FE    (1U << 1)
#define USART_SR_RXNE  (1U << 5)
#define USART_SR_TC    (1U << 6)
#define USART_SR_TXE   (1U << 7)
#define USART_CR1_RE     (1U << 2)
#define USART_CR1_TE     (1U << 3)
#define USART_CR1_RXNEIE (1U << 5)
#define USART_CR1_PCE    (1U << 10)
#define USART_CR1_M      (1U << 12)
#define USART_CR1_UE     (1U << 13)

#define CLOCK_HZ       16000000U
#define BAUD_RATE      19200U
#define SLAVE_ADDRESS  1U
#define LED_PIN        5U
#define DRIVER_PIN     8U
#define BUTTON_PIN     13U
#define USART1_IRQ     37U

static uint16_t input_storage[2];
static uint16_t holding_storage[2] = {220U, 40U};
static uint8_t coil_storage[1];
static uint8_t discrete_storage[1];

static modbus_slave_t slave;

void USART1_IRQHandler(void);
int main(void);

static void write_pin(uint32_t pin, uint32_t high)
{
    GPIOA_BSRR = (high != 0U) ? (1UL << pin) : (1UL << (pin + 16U));
}

static int validate_holding(void *user_ctx, uint16_t address, uint16_t new_value)
{
    (void)user_ctx;
    return (new_value > ((address == 0U) ? 500U : 100U)) ? 1 : 0;
}

static void on_coil_changed(void *user_ctx, uint16_t address, uint8_t old_value, uint8_t new_value)
{
    (void)user_ctx;
    (void)old_value;
    if (address == 0U)
    {
        write_pin(LED_PIN, new_value);
    }
}

static modbus_register_block_t input_blocks[] = {
    {0U, 2U, input_storage, 1U, NULL, NULL, NULL}
};
static modbus_register_block_t holding_blocks[] = {
    {0U, 2U, holding_storage, 0U, validate_holding, NULL, NULL}
};
static modbus_coil_block_t coil_blocks[] = {
    {0U, 2U, coil_storage, 0U, NULL, on_coil_changed, NULL}
};
static modbus_coil_block_t discrete_blocks[] = {
    {0U, 1U, discrete_storage, 1U, NULL, NULL, NULL}
};
static const modbus_regmap_t regmap = {
    holding_blocks, 1U, input_blocks, 1U, coil_blocks, 1U, discrete_blocks, 1U
};

/* The library calls this from modbus_slave_poll(). It returns when the last
 * stop bit has left, so the driver never cuts off the end of an answer. */
static int uart_transmit(void *ctx, const uint8_t *data, size_t len)
{
    size_t i;

    (void)ctx;
    write_pin(DRIVER_PIN, 1U);
    for (i = 0U; i < len; i++)
    {
        while ((USART1_SR & USART_SR_TXE) == 0U)
        {
        }
        USART1_DR = data[i];
    }
    while ((USART1_SR & USART_SR_TC) == 0U)
    {
    }
    write_pin(DRIVER_PIN, 0U);
    input_storage[1]++;
    return 0;
}

static uint32_t time_us(void *ctx)
{
    (void)ctx;
    return TIM2_CNT;
}

void USART1_IRQHandler(void)
{
    uint32_t status = USART1_SR;
    uint8_t byte = (uint8_t)USART1_DR; /* reading both clears the flags */

    if ((status & USART_SR_RXNE) != 0U)
    {
        /* A byte with a parity or framing error is passed on changed. The
         * checksum of the frame then fails and the frame is ignored, as the
         * specification asks. */
        if ((status & (USART_SR_PE | USART_SR_FE)) != 0U)
        {
            byte = (uint8_t)~byte;
        }
        modbus_slave_on_byte_received(&slave, byte);
    }
}

static void hardware_init(void)
{
    RCC_AHB1ENR |= (1U << 0) | (1U << 2); /* ports A and C */
    RCC_APB1ENR |= (1U << 0);             /* TIM2 */
    RCC_APB2ENR |= (1U << 4);             /* USART1 */
    (void)RCC_APB2ENR;                    /* wait until the clocks are on */

    /* The driver must be off before its pin becomes an output. */
    write_pin(DRIVER_PIN, 0U);
    write_pin(LED_PIN, 0U);
    GPIOA_AFRH = (GPIOA_AFRH & ~0x00000FF0U) | 0x00000770U;                 /* PA9, PA10: USART1 */
    GPIOA_PUPDR = (GPIOA_PUPDR & ~(3U << 20)) | (1U << 20);                 /* RX idles high */
    GPIOA_MODER = (GPIOA_MODER & ~((3U << 10) | (0x3FU << 16))) |
                  (1U << 10) | (1U << 16) | (2U << 18) | (2U << 20);

    /* TIM2 has 32 bits, so it counts microseconds and wraps like uint32_t. */
    TIM2_PSC = (CLOCK_HZ / 1000000U) - 1U;
    TIM2_ARR = 0xFFFFFFFFU;
    TIM2_EGR = 1U;
    TIM2_CR1 = 1U;

    /* 9 bits: the parity bit counts as a data bit here. */
    USART1_BRR = (CLOCK_HZ + (BAUD_RATE / 2U)) / BAUD_RATE;
    USART1_CR1 = USART_CR1_UE | USART_CR1_M | USART_CR1_PCE | USART_CR1_RXNEIE | USART_CR1_TE | USART_CR1_RE;
}

int main(void)
{
    static const modbus_slave_config_t config = {
        SLAVE_ADDRESS, &regmap, {uart_transmit, time_us, NULL}, BAUD_RATE, 11U
    };
    uint32_t second_start;

    hardware_init();
    if (modbus_slave_init(&slave, &config) != MODBUS_SLAVE_OK)
    {
        for (;;)
        {
        }
    }
    NVIC_ISER1 = 1UL << (USART1_IRQ - 32U); /* only now can bytes reach the library */
    second_start = time_us(NULL);

    for (;;)
    {
        if ((time_us(NULL) - second_start) >= 1000000U)
        {
            second_start += 1000000U;
            input_storage[0]++;
        }
        discrete_storage[0] = ((GPIOC_IDR & (1U << BUTTON_PIN)) == 0U) ? 1U : 0U;
        modbus_slave_poll(&slave);
    }
}
