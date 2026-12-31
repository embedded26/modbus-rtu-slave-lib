/* The lwIP tests run on the PC: an lwIP assertion must fail the test program. */
#ifndef ARCH_CC_H
#define ARCH_CC_H

#include <stdio.h>
#include <stdlib.h>

#define LWIP_PLATFORM_ASSERT(message) \
    do { fprintf(stderr, "lwIP assertion: %s, %s:%d\n", (message), __FILE__, __LINE__); abort(); } while (0)
#define LWIP_PLATFORM_DIAG(message)

#endif
