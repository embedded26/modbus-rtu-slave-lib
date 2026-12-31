/**
 * @file test_modbus_lwip.c
 * @brief examples/lwip/modbus_lwip.c with the real lwIP, on the PC.
 *
 * Server and clients run in one lwIP and talk over a simulated wire that can
 * lose packets. The options are those of the STM32F446 firmware, except for a
 * larger number of connections, because the clients need some too. Time is a
 * variable, so the tests are fast and always run in the same way.
 */
#include "modbus_lwip.h"

#include "lwip/inet_chksum.h"
#include "lwip/init.h"
#include "lwip/memp.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/stats.h"
#include "lwip/timeouts.h"

#include "unity.h"

#define PORT 502U
#define ANSWER_LEN 259U /* the longest: header, function, count, 125 registers */
#define WIRE_LEN 256U

static uint16_t registers[125];
static modbus_register_block_t holding[] = {{0U, 125U, registers, 0U, NULL, NULL, NULL}};
static const modbus_regmap_t regmap = {holding, 1U, NULL, 0U, NULL, 0U, NULL, 0U};
static modbus_lwip_server_t server;

/* --- Time and wire ----------------------------------------------------- */

static u32_t now_ms;
static struct netif wire;
static struct pbuf *on_wire[WIRE_LEN];
static unsigned wire_len;
static unsigned loss_percent;
static uint32_t random_state;
static u16_t cut_port; /* packets from and to this port are lost, 0: none */
static unsigned resets_seen;

u32_t sys_now(void)
{
    return now_ms;
}

static unsigned random_below(unsigned limit)
{
    random_state = (random_state * 1664525U) + 1013904223U;
    return (random_state >> 16) % limit;
}

static err_t wire_output(struct netif *netif, struct pbuf *p, const ip4_addr_t *address)
{
    struct tcp_hdr header;

    (void)netif;
    (void)address;
    if (pbuf_copy_partial(p, &header, sizeof(header), IP_HLEN) == sizeof(header))
    {
        if ((cut_port != 0U) && ((lwip_ntohs(header.src) == cut_port) || (lwip_ntohs(header.dest) == cut_port)))
        {
            return ERR_OK;
        }
        if ((TCPH_FLAGS(&header) & TCP_RST) != 0U)
        {
            resets_seen++;
        }
    }
    if ((random_below(100U) >= loss_percent) && (wire_len < WIRE_LEN))
    {
        struct pbuf *copy = pbuf_alloc(PBUF_RAW, p->tot_len, PBUF_POOL);

        if (copy != NULL)
        {
            (void)pbuf_copy(copy, p);
            on_wire[wire_len++] = copy;
        }
    }
    return ERR_OK;
}

static err_t wire_init(struct netif *netif)
{
    netif->output = wire_output;
    netif->mtu = SLIP_MAX_SIZE;
    return ERR_OK;
}

static void run_ms(unsigned duration)
{
    unsigned i;

    for (i = 0U; i < duration; i++)
    {
        unsigned rounds;

        for (rounds = 0U; (wire_len != 0U) && (rounds < 1000U); rounds++)
        {
            struct pbuf *p = on_wire[0];

            wire_len--;
            memmove(&on_wire[0], &on_wire[1], wire_len * sizeof(on_wire[0]));
            if (wire.input(p, &wire) != ERR_OK)
            {
                pbuf_free(p);
            }
        }
        now_ms++;
        sys_check_timeouts();
    }
}

/* --- Clients ------------------------------------------------------------ */

typedef struct
{
    struct tcp_pcb *pcb;
    int connected;
    int ended;  /* the server has closed normally */
    int reset;  /* the connection was reset */
    int reads;  /* 0: the client does not read, so its window fills up */
    struct pbuf *unread;
    uint8_t data[20000];
    size_t len;
} client_t;

static client_t clients[MODBUS_LWIP_MAX_CLIENTS + 1];

static void read_data(client_t *client)
{
    if (client->unread != NULL)
    {
        u16_t len = client->unread->tot_len;

        pbuf_copy_partial(client->unread, &client->data[client->len], len, 0U);
        client->len += len;
        pbuf_free(client->unread);
        client->unread = NULL;
        if (client->pcb != NULL)
        {
            tcp_recved(client->pcb, len);
        }
    }
}

static err_t client_received(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    client_t *client = arg;

    (void)pcb;
    (void)err;
    if (p == NULL)
    {
        client->ended = 1;
        return ERR_OK;
    }
    if (client->unread == NULL)
    {
        client->unread = p;
    }
    else
    {
        pbuf_cat(client->unread, p);
    }
    if (client->reads)
    {
        read_data(client);
    }
    return ERR_OK;
}

static err_t client_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    (void)pcb;
    ((client_t *)arg)->connected = (err == ERR_OK);
    return ERR_OK;
}

static void client_error(void *arg, err_t err)
{
    client_t *client = arg;

    (void)err;
    client->reset = 1;
    client->pcb = NULL;
}

static client_t *open_client(unsigned index)
{
    client_t *client = &clients[index];
    unsigned waited;

    memset(client, 0, sizeof(*client));
    client->reads = 1;
    client->pcb = tcp_new();
    tcp_arg(client->pcb, client);
    tcp_recv(client->pcb, client_received);
    tcp_err(client->pcb, client_error);
    tcp_nagle_disable(client->pcb);
    tcp_connect(client->pcb, netif_ip_addr4(&wire), PORT, client_connected);
    for (waited = 0U; (waited < 60000U) && !client->connected; waited++)
    {
        run_ms(1U);
    }
    run_ms(3U);
    return client;
}

static void close_client(client_t *client)
{
    if (client->pcb != NULL)
    {
        tcp_arg(client->pcb, NULL);
        tcp_recv(client->pcb, NULL);
        tcp_err(client->pcb, NULL);
        tcp_abort(client->pcb);
        client->pcb = NULL;
    }
    if (client->unread != NULL)
    {
        pbuf_free(client->unread);
        client->unread = NULL;
    }
}

static void send_bytes(client_t *client, const uint8_t *data, size_t len)
{
    if (client->pcb != NULL)
    {
        tcp_write(client->pcb, data, (u16_t)len, TCP_WRITE_FLAG_COPY);
        tcp_output(client->pcb);
    }
}

/** A request for all 125 registers. The transaction identifier is the number. */
static void make_request(uint8_t *request, unsigned number)
{
    const uint8_t template[12] = {0U, 0U, 0U, 0U, 0U, 6U, 1U, 3U, 0U, 0U, 0U, 125U};

    memcpy(request, template, 12U);
    request[0] = (uint8_t)(number >> 8);
    request[1] = (uint8_t)number;
}

static void ask(client_t *client, unsigned number)
{
    uint8_t request[12];

    make_request(request, number);
    send_bytes(client, request, sizeof(request));
}

/** The client has got exactly the answers 0 to count - 1, in order and complete. */
static int has_answers(const client_t *client, unsigned count)
{
    unsigned i;
    unsigned k;

    if (client->len != (count * ANSWER_LEN))
    {
        return 0;
    }
    for (i = 0U; i < count; i++)
    {
        const uint8_t *answer = &client->data[i * ANSWER_LEN];
        const uint8_t header[9] = {(uint8_t)(i >> 8), (uint8_t)i, 0U, 0U, 0U, 253U, 1U, 3U, 250U};

        if (memcmp(answer, header, sizeof(header)) != 0)
        {
            return 0;
        }
        for (k = 0U; k < 125U; k++)
        {
            if (((answer[9U + (2U * k)] << 8) | answer[10U + (2U * k)]) != registers[k])
            {
                return 0;
            }
        }
    }
    return 1;
}

/* --- Every test starts and ends with nothing allocated -------------------- */

static mem_size_t idle_heap;

static void begin(void)
{
    unsigned i;

    loss_percent = 0U;
    cut_port = 0U;
    resets_seen = 0U;
    random_state = 1U;
    for (i = 0U; i < 125U; i++)
    {
        registers[i] = (uint16_t)(i * 517U);
    }
}

static void end(void)
{
    unsigned i;

    loss_percent = 0U;
    cut_port = 0U;
    for (i = 0U; i <= MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        close_client(&clients[i]);
    }
    run_ms(150000U); /* longer than TIME_WAIT */
    TEST_ASSERT_EQUAL_UINT(0U, modbus_lwip_client_count(&server));
    TEST_ASSERT_EQUAL_UINT(0U, lwip_stats.memp[MEMP_TCP_PCB]->used);
    TEST_ASSERT_EQUAL_UINT(0U, lwip_stats.memp[MEMP_TCP_SEG]->used);
    TEST_ASSERT_EQUAL_UINT(0U, lwip_stats.memp[MEMP_PBUF_POOL]->used);
    TEST_ASSERT_EQUAL_UINT(idle_heap, lwip_stats.mem.used);
}

/* --- Tests ---------------------------------------------------------------- */

static void test_request_in_single_bytes(void)
{
    uint8_t request[12];
    client_t *client;
    unsigned i;

    begin();
    client = open_client(0U);
    TEST_ASSERT_TRUE(client->connected);
    TEST_ASSERT_EQUAL_UINT(1U, modbus_lwip_client_count(&server));
    make_request(request, 0U);
    for (i = 0U; i < sizeof(request); i++)
    {
        TEST_ASSERT_EQUAL_UINT(0U, client->len);
        send_bytes(client, &request[i], 1U);
        run_ms(2U);
    }
    TEST_ASSERT_TRUE(has_answers(client, 1U));
    end();
}

static void test_client_that_does_not_read_is_slowed_down_and_not_dropped(void)
{
    client_t *slow;
    client_t *other;
    unsigned sent = 0U;
    unsigned i;

    begin();
    slow = open_client(0U);
    other = open_client(1U);
    slow->reads = 0;
    for (i = 0U; i < 1000U; i++)
    {
        if ((sent < 70U) && (tcp_sndbuf(slow->pcb) >= 12U) && (tcp_sndqueuelen(slow->pcb) < 8U))
        {
            ask(slow, sent++);
        }
        run_ms(1U);
    }
    /* The answers to 70 requests are 18 kB, far more than the server can store. */
    TEST_ASSERT_FALSE(slow->reset);
    TEST_ASSERT_TRUE(server.clients[0].pending != NULL);
    ask(other, 0U);
    run_ms(5U);
    TEST_ASSERT_TRUE(has_answers(other, 1U));

    slow->reads = 1;
    read_data(slow);
    for (i = 0U; i < 60000U; i++)
    {
        if ((sent < 70U) && (tcp_sndbuf(slow->pcb) >= 12U) && (tcp_sndqueuelen(slow->pcb) < 8U))
        {
            ask(slow, sent++);
        }
        run_ms(1U);
    }
    TEST_ASSERT_EQUAL_UINT(70U, sent);
    TEST_ASSERT_TRUE(has_answers(slow, 70U));
    end();
}

static void test_all_answers_arrive_before_the_connection_ends(void)
{
    client_t *client;
    uint8_t requests[12U * 20U];
    unsigned i;

    /* The client sends 20 requests and closes its side at once. */
    begin();
    client = open_client(0U);
    for (i = 0U; i < 20U; i++)
    {
        make_request(&requests[12U * i], i);
    }
    send_bytes(client, requests, sizeof(requests));
    tcp_shutdown(client->pcb, 0, 1);
    run_ms(20000U);
    TEST_ASSERT_TRUE(has_answers(client, 20U));
    TEST_ASSERT_TRUE(client->ended);
    TEST_ASSERT_FALSE(client->reset);
    TEST_ASSERT_EQUAL_UINT(0U, modbus_lwip_client_count(&server));
    end();
}

static void test_impossible_length_ends_the_connection_after_the_good_answers(void)
{
    client_t *client;
    uint8_t data[12U + 12U + 200U];

    begin();
    client = open_client(0U);
    memset(data, 0xFF, sizeof(data));
    make_request(data, 0U);
    make_request(&data[12], 1U);
    send_bytes(client, data, sizeof(data));
    run_ms(1000U);
    TEST_ASSERT_TRUE(has_answers(client, 2U));
    TEST_ASSERT_TRUE(client->ended);
    TEST_ASSERT_EQUAL_UINT(0U, resets_seen);
    TEST_ASSERT_EQUAL_UINT(0U, modbus_lwip_client_count(&server));
    end();
}

static void test_new_client_replaces_the_one_silent_for_the_longest_time(void)
{
    unsigned i;

    begin();
    for (i = 0U; i < MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        (void)open_client(i);
    }
    ask(&clients[0], 0U); /* so clients[1] is now the oldest */
    run_ms(5U);
    (void)open_client(MODBUS_LWIP_MAX_CLIENTS);
    TEST_ASSERT_TRUE(clients[1].reset);
    TEST_ASSERT_EQUAL_UINT(MODBUS_LWIP_MAX_CLIENTS, modbus_lwip_client_count(&server));
    for (i = 2U; i <= MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        ask(&clients[i], 0U);
    }
    run_ms(5U);
    for (i = 0U; i <= MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        TEST_ASSERT_TRUE((i == 1U) || has_answers(&clients[i], 1U));
    }
    end();
}

static void test_vanished_client_frees_its_place(void)
{
    client_t *gone;

    begin();
    gone = open_client(0U);
    (void)open_client(1U);
    ask(gone, 0U);
    run_ms(5U);
    cut_port = gone->pcb->local_port;
    run_ms(MODBUS_LWIP_KEEP_IDLE_MS + 16000U);
    TEST_ASSERT_EQUAL_UINT(1U, modbus_lwip_client_count(&server)); /* the other one answers the probes */
    end();
}

static void test_client_that_vanishes_with_requests_waiting_frees_everything(void)
{
    client_t *gone;
    unsigned i;

    begin();
    gone = open_client(0U);
    gone->reads = 0;
    for (i = 0U; i < 12U; i++)
    {
        ask(gone, i);
        run_ms(20U);
    }
    TEST_ASSERT_TRUE(server.clients[0].pending != NULL);
    cut_port = gone->pcb->local_port;
    run_ms(1200000U); /* all retries of lwIP */
    TEST_ASSERT_EQUAL_UINT(0U, modbus_lwip_client_count(&server));
    end();
}

static void test_reset_by_the_client_frees_its_place(void)
{
    begin();
    ask(open_client(0U), 0U);
    close_client(&clients[0]);
    run_ms(5U);
    TEST_ASSERT_EQUAL_UINT(0U, modbus_lwip_client_count(&server));
    ask(open_client(0U), 0U);
    run_ms(5U);
    TEST_ASSERT_TRUE(has_answers(&clients[0], 1U));
    end();
}

static void test_lost_packets_do_not_change_the_answers(void)
{
    client_t *client;
    unsigned i;

    begin();
    loss_percent = 20U;
    client = open_client(0U);
    for (i = 0U; i < 30U; i++)
    {
        unsigned waited;

        /* Not longer than needed: three lost keep-alive probes would rightly end the connection. */
        ask(client, i);
        for (waited = 0U; (waited < 100000U) && (client->len < ((i + 1U) * ANSWER_LEN)); waited++)
        {
            run_ms(1U);
        }
    }
    TEST_ASSERT_TRUE(has_answers(client, 30U));
    end();
}

/** A SYN from an address that never answers. */
static void send_syn(unsigned number)
{
    struct
    {
        struct ip_hdr ip;
        struct tcp_hdr tcp;
    } packet;
    ip4_addr_t source;
    struct pbuf *tcp;
    struct pbuf *p;

    IP4_ADDR(&source, 10, 0, 0, number);
    memset(&packet, 0, sizeof(packet));
    IPH_VHL_SET(&packet.ip, 4, 5);
    IPH_LEN_SET(&packet.ip, lwip_htons(sizeof(packet)));
    IPH_TTL_SET(&packet.ip, 64);
    IPH_PROTO_SET(&packet.ip, IP_PROTO_TCP);
    ip4_addr_copy(packet.ip.src, source);
    ip4_addr_copy(packet.ip.dest, *netif_ip4_addr(&wire));
    IPH_CHKSUM_SET(&packet.ip, inet_chksum(&packet.ip, sizeof(packet.ip)));
    packet.tcp.src = lwip_htons(40000U);
    packet.tcp.dest = lwip_htons(PORT);
    packet.tcp.wnd = lwip_htons(1000U);
    TCPH_HDRLEN_FLAGS_SET(&packet.tcp, 5, TCP_SYN);
    tcp = pbuf_alloc(PBUF_RAW, sizeof(packet.tcp), PBUF_RAM);
    pbuf_take(tcp, &packet.tcp, sizeof(packet.tcp));
    packet.tcp.chksum = inet_chksum_pseudo(tcp, IP_PROTO_TCP, sizeof(packet.tcp), &source, netif_ip4_addr(&wire));
    pbuf_free(tcp);
    p = pbuf_alloc(PBUF_RAW, sizeof(packet), PBUF_POOL);
    pbuf_take(p, &packet, sizeof(packet));
    if (wire.input(p, &wire) != ERR_OK)
    {
        pbuf_free(p);
    }
}

static void test_half_open_connections_push_out_no_client(void)
{
    unsigned i;

    begin();
    for (i = 0U; i < MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        (void)open_client(i);
    }
    for (i = 1U; i < 100U; i++)
    {
        send_syn(i);
        run_ms(10U);
    }
    TEST_ASSERT_TRUE(lwip_stats.memp[MEMP_TCP_PCB]->used > (2U * MODBUS_LWIP_MAX_CLIENTS)); /* some are half open */
    for (i = 0U; i < MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        ask(&clients[i], 0U);
    }
    run_ms(20U);
    for (i = 0U; i < MODBUS_LWIP_MAX_CLIENTS; i++)
    {
        TEST_ASSERT_TRUE(has_answers(&clients[i], 1U));
    }
    end();
}

static void test_full_heap_ends_the_connection_and_the_server_recovers(void)
{
    static void *blocks[2000];
    unsigned count = 0U;
    client_t *client;

    begin();
    client = open_client(0U);
    ask(client, 0U); /* on the wire before the heap is full */
    while ((count < 2000U) && ((blocks[count] = mem_malloc(200U)) != NULL))
    {
        count++;
    }
    run_ms(100U);
    TEST_ASSERT_EQUAL_UINT(0U, client->len);
    TEST_ASSERT_EQUAL_UINT(0U, modbus_lwip_client_count(&server));
    while (count > 0U)
    {
        mem_free(blocks[--count]);
    }
    close_client(client);
    run_ms(10U);
    client = open_client(0U);
    ask(client, 0U);
    run_ms(5U);
    TEST_ASSERT_TRUE(has_answers(client, 1U));
    end();
}

static void test_start_reports_errors(void)
{
    static modbus_lwip_server_t second;

    begin();
    TEST_ASSERT_EQUAL_INT(ERR_ARG, modbus_lwip_start(NULL, &regmap, PORT));
    TEST_ASSERT_EQUAL_INT(ERR_ARG, modbus_lwip_start(&second, NULL, PORT));
    TEST_ASSERT_EQUAL_INT(ERR_USE, modbus_lwip_start(&second, &regmap, PORT));
    TEST_ASSERT_EQUAL_INT(ERR_MEM, modbus_lwip_start(&second, &regmap, PORT + 1U)); /* one listener only */
    end();
}

int main(void)
{
    ip4_addr_t address;
    ip4_addr_t mask;

    lwip_init();
    IP4_ADDR(&address, 192, 168, 7, 2);
    IP4_ADDR(&mask, 255, 255, 255, 0);
    netif_add(&wire, &address, &mask, IP4_ADDR_ANY4, NULL, wire_init, ip_input);
    netif_set_default(&wire);
    netif_set_up(&wire);
    netif_set_link_up(&wire);
    if (modbus_lwip_start(&server, &regmap, PORT) != ERR_OK)
    {
        return 1;
    }
    idle_heap = lwip_stats.mem.used;

    UNITY_BEGIN();
    RUN_TEST(test_request_in_single_bytes);
    RUN_TEST(test_client_that_does_not_read_is_slowed_down_and_not_dropped);
    RUN_TEST(test_all_answers_arrive_before_the_connection_ends);
    RUN_TEST(test_impossible_length_ends_the_connection_after_the_good_answers);
    RUN_TEST(test_new_client_replaces_the_one_silent_for_the_longest_time);
    RUN_TEST(test_vanished_client_frees_its_place);
    RUN_TEST(test_client_that_vanishes_with_requests_waiting_frees_everything);
    RUN_TEST(test_reset_by_the_client_frees_its_place);
    RUN_TEST(test_lost_packets_do_not_change_the_answers);
    RUN_TEST(test_half_open_connections_push_out_no_client);
    RUN_TEST(test_full_heap_ends_the_connection_and_the_server_recovers);
    RUN_TEST(test_start_reports_errors);
    return UNITY_END();
}
