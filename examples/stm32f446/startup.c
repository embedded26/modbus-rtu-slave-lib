/**
 * @file startup.c
 * @brief Vector table and reset code for the STM32F446RE, with the
 * interrupts that the examples use.
 */
#include <stdint.h>

extern uint32_t data_start[], data_end[], data_load[], bss_start[], bss_end[], stack_top[];

int main(void);
void reset_handler(void);
void default_handler(void);

/* A program that defines one of these replaces the weak one. */
void SysTick_Handler(void) __attribute__((weak, alias("default_handler")));
void USART1_IRQHandler(void) __attribute__((weak, alias("default_handler")));
void USART2_IRQHandler(void) __attribute__((weak, alias("default_handler")));

/* A fault, or an interrupt without a handler, stops here for a debugger. */
void default_handler(void)
{
    for (;;)
    {
    }
}

void reset_handler(void)
{
    const uint32_t *from = data_load;
    uint32_t *to;

    for (to = data_start; to < data_end; to++)
    {
        *to = *from;
        from++;
    }
    for (to = bss_start; to < bss_end; to++)
    {
        *to = 0U;
    }
    (void)main();
    default_handler();
}

typedef void (*vector_t)(void);

struct vector_table
{
    uint32_t *stack;
    vector_t exceptions[15];
    vector_t interrupts[97];
};

__attribute__((section(".vectors"), used))
static const struct vector_table vectors = {
    stack_top,
    {reset_handler, default_handler, default_handler, default_handler, default_handler, default_handler,
     0, 0, 0, 0, default_handler, default_handler, 0, default_handler, SysTick_Handler},
    {[37] = USART1_IRQHandler, [38] = USART2_IRQHandler}
};
