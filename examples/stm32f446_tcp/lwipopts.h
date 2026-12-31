/**
 * @file lwipopts.h
 * @brief lwIP for a Modbus TCP server without an RTOS: IPv4, TCP and ping.
 *
 * All memory is static and sized for the worst case of MODBUS_LWIP_MAX_CLIENTS
 * clients that send as much as they may and read nothing. The tests in
 * test/lwip use this file too.
 */
#ifndef LWIPOPTS_H
#define LWIPOPTS_H

#define MODBUS_LWIP_MAX_CLIENTS 4

/* Without an RTOS. Interrupts never call lwIP, so it needs no locks. */
#define NO_SYS                1
#define SYS_LIGHTWEIGHT_PROT  0
#define LWIP_SOCKET           0
#define LWIP_NETCONN          0

/* Protocols. What is off cannot be attacked. */
#define LWIP_TCP              1
#define LWIP_ICMP             1
#define LWIP_UDP              0
#define LWIP_RAW              0
#define LWIP_ARP              0 /* a serial line has no addresses below IP; Ethernet needs 1 */
#define IP_REASSEMBLY         0
#define IP_FRAG               0

/* The serial line. 576 bytes take 50 ms at 115200 baud, so one long packet does
 * not hold up the others for long. */
#define SLIP_MAX_SIZE         576
#define TCP_MSS               (SLIP_MAX_SIZE - 40)

/* What one client may have on its way, in each direction. */
#define TCP_WND               (2 * TCP_MSS)
#define TCP_SND_BUF           (2 * TCP_MSS)
#define TCP_SND_QUEUELEN      12

/* Off: a request fits into one segment, so there is little to gain. It also keeps
 * the device clear of CVE-2026-147166 in lwIP 2.2.1 and older. */
#define TCP_QUEUE_OOSEQ       0

#define LWIP_TCP_KEEPALIVE    1
#define TCP_LISTEN_BACKLOG    1

/* Clients, and as many connections that are being opened or closed. */
#ifndef MEMP_NUM_TCP_PCB
#define MEMP_NUM_TCP_PCB      (2 * MODBUS_LWIP_MAX_CLIENTS)
#endif
#define MEMP_NUM_TCP_PCB_LISTEN 1
#define MEMP_NUM_TCP_SEG      (MEMP_NUM_TCP_PCB * TCP_SND_QUEUELEN)

/* Received packets: each client can hold two, one in modbus_lwip.c and one in
 * lwIP. The others are for packets that are just arriving. */
#define PBUF_POOL_SIZE        (2 * MODBUS_LWIP_MAX_CLIENTS + 4)

/* Answers wait here until they are acknowledged: the data, and about 80 bytes
 * for the headers of each segment. */
#ifndef MEM_ALIGNMENT
#define MEM_ALIGNMENT         4
#endif
#define MEM_SIZE              (MEMP_NUM_TCP_PCB * (TCP_SND_BUF + (TCP_SND_QUEUELEN * 80)))

#ifndef LWIP_STATS
#define LWIP_STATS            0
#endif

#endif /* LWIPOPTS_H */
