/*
 * Runs a sketch on a simulated Arduino Uno (simavr) and connects its serial port to a
 * pseudo-terminal, whose path is the last line on stdout. Runs at real speed for RUN_SECONDS.
 *
 * Exits with 1 if the program crashed or sent a byte while the RS-485 driver pin (2) was low.
 */
#define _DEFAULT_SOURCE
#include <fcntl.h>
#include <pty.h>
#include <simavr/avr_ioport.h>
#include <simavr/avr_uart.h>
#include <simavr/sim_avr.h>
#include <simavr/sim_elf.h>
#include <stdio.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define CPU_HZ 16000000UL
#define CYCLES_PER_CHAR (CPU_HZ * 10UL / 19200UL)
#define RUN_SECONDS 15.0

static int pty;
static int uart_full;
static uint32_t driver_enabled;
static unsigned long sent;
static unsigned long sent_without_driver;

static void on_byte_sent(struct avr_irq_t *irq, uint32_t value, void *ctx)
{
    uint8_t byte = (uint8_t)value;

    (void)irq;
    (void)ctx;
    sent++;
    sent_without_driver += driver_enabled ? 0U : 1U;
    if (write(pty, &byte, 1) != 1)
    {
        perror("write");
    }
}

static void on_full(struct avr_irq_t *irq, uint32_t value, void *ctx)
{
    (void)irq;
    (void)value;
    uart_full = (ctx != NULL);
}

static void on_driver_pin(struct avr_irq_t *irq, uint32_t value, void *ctx)
{
    (void)irq;
    (void)ctx;
    driver_enabled = value;
}

static double seconds(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}

int main(int argc, char **argv)
{
    elf_firmware_t firmware = {0};
    struct termios raw = {0};
    char path[64];
    uint32_t flags = 0;
    int slave;
    avr_t *avr;
    avr_irq_t *input;
    avr_cycle_count_t next = 0;
    double start;

    if (argc != 2 || elf_read_firmware(argv[1], &firmware) != 0)
    {
        fprintf(stderr, "usage: %s sketch.elf\n", argv[0]);
        return 2;
    }
    avr = avr_make_mcu_by_name("atmega328p");
    if (avr == NULL || avr_init(avr) != 0)
    {
        return 2;
    }
    avr_load_firmware(avr, &firmware);
    avr->frequency = CPU_HZ;

    cfmakeraw(&raw);
    if (openpty(&pty, &slave, path, &raw, NULL) != 0 || fcntl(pty, F_SETFL, O_NONBLOCK) != 0)
    {
        perror("openpty");
        return 2;
    }

    avr_ioctl(avr, AVR_IOCTL_UART_GET_FLAGS('0'), &flags);
    flags &= ~(uint32_t)AVR_UART_FLAG_STDIO;
    avr_ioctl(avr, AVR_IOCTL_UART_SET_FLAGS('0'), &flags);
    input = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUTPUT), on_byte_sent, NULL);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUT_XON), on_full, NULL);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUT_XOFF), on_full, avr);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ('D'), 2), on_driver_pin, NULL);

    puts(path);
    fflush(stdout);
    start = seconds();
    for (;;)
    {
        int state = avr_run(avr);
        double ahead;
        uint8_t byte;

        if (state == cpu_Done || state == cpu_Crashed)
        {
            fprintf(stderr, "The program stopped\n");
            return 1;
        }
        if (avr->cycle < next)
        {
            continue;
        }
        next = avr->cycle + CYCLES_PER_CHAR;
        if (!uart_full && read(pty, &byte, 1) == 1)
        {
            avr_raise_irq(input, byte);
        }
        ahead = (double)avr->cycle / (double)CPU_HZ - (seconds() - start);
        if (ahead > 0.001)
        {
            usleep((useconds_t)(ahead * 1e6));
        }
        if ((double)avr->cycle / (double)CPU_HZ > RUN_SECONDS)
        {
            break;
        }
    }
    fprintf(stderr, "%lu bytes sent, %lu of them with the driver pin low\n", sent, sent_without_driver);
    return (sent == 0U || sent_without_driver != 0U) ? 1 : 0;
}
