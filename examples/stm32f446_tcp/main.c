/**
 * @file main.c
 * @brief Modbus TCP server on a Nucleo-F446RE with lwIP, without an RTOS and
 * without vendor libraries.
 *
 * The STM32F446 has no Ethernet. IP therefore runs over the serial port that
 * the board offers on its USB cable, with SLIP (RFC 1055). It is the same TCP/IP,
 * and needs nothing but the cable. For a chip with Ethernet, replace the SLIP
 * interface with the Ethernet driver of the chip. ../lwip stays as it is.
 *
 * Address: 192.168.7.2, port 502. The PC side is ../tools/slip_bridge.py.
 * Serial line: USART2 on PA2 and PA3, 115200 baud, 8 data bits, no parity.
 *
 * Register map:
 *   Input registers:   0 seconds since reset, 1 connected clients
 *   Holding registers: 0 setpoint in 0.1 C, 0 to 500; 1 fan speed in percent, 0 to 100
 *   Coils:             0 the green LED (PA5), 1 free
 *   Discrete inputs:   0 the blue button (PC13), 1 while pressed
 *
 * The clocks stay as they are after reset: 16 MHz from the internal oscillator.
 * Its error can reach 1 %, which is fine for a serial line.
 */
#include <stddef.h>
#include <stdint.h>

#include "lwip/init.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/sio.h"
#include "lwip/timeouts.h"
#include "netif/slipif.h"

#include "modbus_lwip.h"

#define REG(address) (*(volatile uint32_t *)(address))

#define RCC_AHB1ENR   REG(0x40023830U)
#define RCC_APB1ENR   REG(0x40023840U)
#define GPIOA_MODER   REG(0x40020000U)
#define GPIOA_PUPDR   REG(0x4002000CU)
#define GPIOA_BSRR    REG(0x40020018U)
#define GPIOA_AFRL    REG(0x40020020U)
#define GPIOC_IDR     REG(0x40020810U)
#define USART2_SR     REG(0x40004400U)
#define USART2_DR     REG(0x40004404U)
#define USART2_BRR    REG(0x40004408U)
#define USART2_CR1    REG(0x4000440CU)
#define IWDG_KR       REG(0x40003000U)
#define IWDG_PR       REG(0x40003004U)
#define IWDG_RLR      REG(0x40003008U)
#define IWDG_SR       REG(0x4000300CU)
#define SYST_CSR      REG(0xE000E010U)
#define SYST_RVR      REG(0xE000E014U)
#define SYST_CVR      REG(0xE000E018U)
#define NVIC_ISER1    REG(0xE000E104U)
#define DBGMCU_APB1_FZ REG(0xE0042008U)

#define USART_SR_FE      (1U << 1)
#define USART_SR_NF      (1U << 2)
#define USART_SR_ORE     (1U << 3)
#define USART_SR_RXNE    (1U << 5)
#define USART_SR_TXE     (1U << 7)
#define USART_CR1_RE     (1U << 2)
#define USART_CR1_TE     (1U << 3)
#define USART_CR1_RXNEIE (1U << 5)
#define USART_CR1_TXEIE  (1U << 7)
#define USART_CR1_UE     (1U << 13)

#define CLOCK_HZ       16000000U
#define BAUD_RATE      115200U
#define LED_PIN        5U
#define BUTTON_PIN     13U
#define USART2_IRQ     38U
#define SLIP_END_BYTE  0xC0U

/* --- Register map ------------------------------------------------------- */

static uint16_t input_storage[2];
static uint16_t holding_storage[2] = {220U, 40U};
static uint8_t coil_storage[1];
static uint8_t discrete_storage[1];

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
        GPIOA_BSRR = (new_value != 0U) ? (1UL << LED_PIN) : (1UL << (LED_PIN + 16U));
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

/* --- Time and errors ------------------------------------------------------ */

static volatile uint32_t milliseconds;

void SysTick_Handler(void);
void USART2_IRQHandler(void);
int main(void);

void SysTick_Handler(void)
{
    milliseconds++;
}

/** lwIP reads the time here. */
u32_t sys_now(void)
{
    return milliseconds;
}

void stop_on_error(void)
{
    __asm volatile("cpsid i");
    for (;;)
    {
    }
}

/* --- Serial line ------------------------------------------------------------ */

/* One side writes "in", the other one "out", so no lock is needed. The sizes are
 * powers of two. The receive ring takes what all clients may send at once:
 * lwIP can be busy for long while it waits for space in the transmit ring. */
#define RX_SIZE 8192U
#define TX_SIZE 2048U

static volatile uint8_t rx_ring[RX_SIZE];
static volatile uint32_t rx_in;
static volatile uint32_t rx_out;
static volatile uint8_t tx_ring[TX_SIZE];
static volatile uint32_t tx_in;
static volatile uint32_t tx_out;

/* Bytes that sio_tryread() may still give out in this pass of the main loop.
 * slipif_poll() reads until there is nothing left. If the answers take longer than
 * the requests, that never happens, and the timers and the watchdog would starve. */
static uint32_t rx_budget;

void USART2_IRQHandler(void)
{
    uint32_t status = USART2_SR;

    if ((status & (USART_SR_RXNE | USART_SR_ORE | USART_SR_NF | USART_SR_FE)) != 0U)
    {
        uint8_t byte = (uint8_t)USART2_DR; /* reading both clears the flags */

        /* SLIP has no checksum of its own. An end mark in place of a damaged
         * or lost byte cuts the packet in two, and IP discards both parts. */
        if ((status & (USART_SR_ORE | USART_SR_NF | USART_SR_FE)) != 0U)
        {
            byte = SLIP_END_BYTE;
        }
        if ((rx_in - rx_out) < RX_SIZE)
        {
            rx_ring[rx_in % RX_SIZE] = byte;
            rx_in++;
        }
        /* else: the packet is damaged, and TCP sends it again */
    }
    if (((status & USART_SR_TXE) != 0U) && ((USART2_CR1 & USART_CR1_TXEIE) != 0U))
    {
        if (tx_out != tx_in)
        {
            USART2_DR = tx_ring[tx_out % TX_SIZE];
            tx_out++;
        }
        else
        {
            USART2_CR1 &= ~USART_CR1_TXEIE;
        }
    }
}

/* The four functions that the SLIP interface of lwIP calls. */

sio_fd_t sio_open(u8_t devnum)
{
    static uint8_t only_line; /* lwIP wants a pointer that is not NULL, and never looks at it */

    (void)devnum;
    return &only_line;
}

void sio_send(u8_t c, sio_fd_t fd)
{
    (void)fd;
    while ((tx_in - tx_out) >= TX_SIZE)
    {
        /* The interrupt makes room for a byte every 87 us. */
    }
    tx_ring[tx_in % TX_SIZE] = c;
    tx_in++;
    /* If the interrupt switches it off between read and write, this switches it on again. */
    USART2_CR1 |= USART_CR1_TXEIE;
}

u32_t sio_tryread(sio_fd_t fd, u8_t *data, u32_t len)
{
    u32_t count = 0U;

    (void)fd;
    while ((count < len) && (rx_out != rx_in) && (rx_budget != 0U))
    {
        rx_budget--;
        data[count] = rx_ring[rx_out % RX_SIZE];
        rx_out++;
        count++;
    }
    return count;
}

/* --- Start ------------------------------------------------------------------- */

static void hardware_init(void)
{
    RCC_AHB1ENR |= (1U << 0) | (1U << 2); /* ports A and C */
    RCC_APB1ENR |= (1U << 17);            /* USART2 */
    (void)RCC_APB1ENR;                    /* wait until the clocks are on */

    GPIOA_BSRR = 1UL << (LED_PIN + 16U);
    GPIOA_AFRL = (GPIOA_AFRL & ~0x0000FF00U) | 0x00007700U; /* PA2, PA3: USART2 */
    GPIOA_PUPDR = (GPIOA_PUPDR & ~(3U << 6)) | (1U << 6);   /* RX idles high */
    GPIOA_MODER = (GPIOA_MODER & ~((0xFU << 4) | (3U << 10))) | (2U << 4) | (2U << 6) | (1U << 10);

    SYST_RVR = (CLOCK_HZ / 1000U) - 1U;
    SYST_CVR = 0U;
    SYST_CSR = 7U; /* processor clock, interrupt, on */

    USART2_BRR = (CLOCK_HZ + (BAUD_RATE / 2U)) / BAUD_RATE;
    USART2_CR1 = USART_CR1_UE | USART_CR1_RXNEIE | USART_CR1_TE | USART_CR1_RE;
    NVIC_ISER1 = 1UL << (USART2_IRQ - 32U);
}

/** Reset the device if the main loop hangs for about 2 seconds, or after a
 * fault, because the fault handler never returns. */
static void watchdog_start(void)
{
    DBGMCU_APB1_FZ |= 1U << 12; /* it stands still while a debugger halts the processor */
    IWDG_KR = 0xCCCCU;          /* on, until the next reset */
    IWDG_KR = 0x5555U;
    IWDG_PR = 3U; /* about 32 kHz / 32 */
    IWDG_RLR = 2000U;
    while (IWDG_SR != 0U)
    {
        /* It takes over the values within a few of its own clock cycles. */
    }
    IWDG_KR = 0xAAAAU;
}

int main(void)
{
    static modbus_lwip_server_t server;
    static struct netif slip;
    ip4_addr_t address;
    ip4_addr_t netmask;
    ip4_addr_t pc;
    uint32_t second_start;

    watchdog_start();
    hardware_init();

    IP4_ADDR(&address, 192, 168, 7, 2);
    IP4_ADDR(&netmask, 255, 255, 255, 0);
    IP4_ADDR(&pc, 192, 168, 7, 1);
    lwip_init();
    if (netif_add(&slip, &address, &netmask, &pc, NULL, slipif_init, ip4_input) == NULL)
    {
        stop_on_error();
    }
    netif_set_default(&slip);
    netif_set_link_up(&slip);
    netif_set_up(&slip);
    if (modbus_lwip_start(&server, &regmap, MODBUS_TCP_PORT) != ERR_OK)
    {
        stop_on_error();
    }
    second_start = sys_now();

    for (;;)
    {
        IWDG_KR = 0xAAAAU;
        rx_budget = SLIP_MAX_SIZE;
        slipif_poll(&slip);
        sys_check_timeouts();

        if ((sys_now() - second_start) >= 1000U)
        {
            second_start += 1000U;
            input_storage[0]++;
        }
        input_storage[1] = (uint16_t)modbus_lwip_client_count(&server);
        discrete_storage[0] = ((GPIOC_IDR & (1U << BUTTON_PIN)) == 0U) ? 1U : 0U;
    }
}
