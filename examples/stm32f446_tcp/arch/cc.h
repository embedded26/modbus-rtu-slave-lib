/**
 * @file cc.h
 * @brief What lwIP needs to know about the compiler and the device.
 */
#ifndef ARCH_CC_H
#define ARCH_CC_H

/** Stops the program. The watchdog then resets the device. */
void stop_on_error(void);

/* lwIP checks its own state with this. The texts would only fill the flash. */
#define LWIP_PLATFORM_ASSERT(message) stop_on_error()
#define LWIP_PLATFORM_DIAG(message)

#endif /* ARCH_CC_H */
