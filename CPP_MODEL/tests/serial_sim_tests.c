#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../serial_sim.h"

static void require(int condition, const char *description)
{
    if(!condition) {
        fprintf(stderr, "FAIL: %s\n", description);
        exit(1);
    }
}

static SERIAL_SIM *make_serial(uint32_t baud, int worker)
{
    SERIAL_SIM *serial = serial_create(baud, worker);
    require(serial != NULL, "create serial transport");
    return serial;
}

static void test_read_and_timing(void)
{
    SERIAL_SIM *serial = make_serial(9600, 0);
    uint8_t input[] = {0, 0x80, 0xff};
    uint64_t frame = serial_host_frame_ns(9600);
    require(serial_available(serial) == 0, "empty RX availability is zero");
    require(serial_read(serial) == -1, "empty read returns -1");
    require(serial_host_send(serial, input, sizeof(input)), "queue host input");
    require(serial_advance(serial, frame - 1), "advance before stop bit");
    require(serial_available(serial) == 0, "availability excludes bytes still on the wire");
    require(serial_read(serial) == -1, "RX byte unavailable before stop bit");
    require(serial_advance(serial, 1), "finish stop bit");
    require(serial_available(serial) == 1 && serial_available(serial) == 1,
            "availability counts received bytes without consuming them");
    require(serial_read(serial) == 0, "NUL is distinct from empty");
    require(serial_advance(serial, frame * 2), "finish remaining frames");
    require(serial_available(serial) == 2, "availability counts completed RX frames");
    require(serial_read(serial) == 128, "high bit is zero extended");
    require(serial_available(serial) == 1, "read reduces RX availability by one");
    require(serial_read(serial) == 255, "0xFF is distinct from empty");
    require(serial_available(serial) == 0, "availability returns to zero after draining RX");
    require((uint32_t)serial_read(serial) == 0xffffffffU, "empty read preserves full-width -1");
    serial_destroy(serial);
}

static void test_rx_overflow_and_wraparound(void)
{
    SERIAL_SIM *serial = make_serial(115200, 0);
    SERIAL_SNAPSHOT state;
    uint8_t input[80];
    unsigned i;
    for(i = 0; i < 80; i++) input[i] = (uint8_t)i;
    require(serial_host_send(serial, input, 80), "queue RX overflow input");
    serial_advance(serial, 1000000000ULL);
    serial_get_snapshot(serial, &state);
    require(state.rx_buffered == 63 && state.rx_received == 63 && state.rx_dropped == 17,
            "RX has 63 slots and drops newest excess bytes");
    for(i = 0; i < 40; i++) require(serial_read(serial) == (int)i, "RX ordering before wrap");
    for(i = 0; i < 40; i++) input[i] = (uint8_t)(i + 80);
    serial_host_send(serial, input, 40);
    serial_advance(serial, 1000000000ULL);
    for(i = 40; i < 63; i++) require(serial_read(serial) == (int)i, "unread RX survives ring wrap");
    for(i = 80; i < 120; i++) require(serial_read(serial) == (int)i, "new RX survives ring wrap");
    require(serial_read(serial) == -1, "discarded RX bytes do not reappear");
    serial_destroy(serial);
}

static void test_host_queue_order(void)
{
    SERIAL_SIM *serial = make_serial(115200, 0);
    SERIAL_SNAPSHOT state;
    uint8_t bytes[300];
    uint64_t frame = serial_host_frame_ns(115200);
    unsigned i;
    for(i = 0; i < 300; i++) bytes[i] = (uint8_t)i;
    serial_host_send(serial, bytes, sizeof(bytes));
    for(i = 0; i < 150; i++) {
        serial_advance(serial, frame);
        require(serial_read(serial) == (uint8_t)i, "first host message crosses wire in order");
    }
    for(i = 0; i < 300; i++) bytes[i] = (uint8_t)(i + 300);
    serial_host_send(serial, bytes, sizeof(bytes));
    for(i = 150; i < 600; i++) {
        serial_advance(serial, frame);
        require(serial_read(serial) == (uint8_t)i, "appended host messages retain order through queue wrap");
    }
    serial_get_snapshot(serial, &state);
    require(state.host_pending == 0 && state.rx_dropped == 0 && serial_read(serial) == -1,
            "host queue drained without duplicate bytes");
    serial_destroy(serial);
}

typedef struct async_operation {
    SERIAL_SIM *serial;
    HANDLE entered;
    int flush;
    uint8_t value;
    int result;
} ASYNC_OPERATION;

static unsigned __stdcall async_main(void *argument)
{
    ASYNC_OPERATION *operation = argument;
    SetEvent(operation->entered);
    operation->result = operation->flush ? serial_flush(operation->serial) :
                                          serial_write(operation->serial, operation->value);
    return 0;
}

static HANDLE start_operation(ASYNC_OPERATION *operation, SERIAL_SIM *serial, int flush, uint8_t value)
{
    HANDLE thread;
    memset(operation, 0, sizeof(*operation));
    operation->serial = serial;
    operation->flush = flush;
    operation->value = value;
    operation->entered = CreateEvent(NULL, TRUE, FALSE, NULL);
    require(operation->entered != NULL, "create thread entry event");
    thread = (HANDLE)_beginthreadex(NULL, 0, async_main, operation, 0, NULL);
    require(thread != NULL, "create test thread");
    require(WaitForSingleObject(operation->entered, 5000) == WAIT_OBJECT_0, "test thread entered");
    return thread;
}

static void join_operation(HANDLE thread, ASYNC_OPERATION *operation)
{
    require(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0, "serial waiter was released");
    CloseHandle(thread);
    CloseHandle(operation->entered);
}

static void test_tx_backpressure(void)
{
    SERIAL_SIM *serial = make_serial(115200, 0);
    SERIAL_SNAPSHOT state;
    ASYNC_OPERATION operation;
    HANDLE writer;
    uint8_t output[66];
    uint64_t frame = serial_avr_frame_ns(115200);
    unsigned i;
    for(i = 0; i < 65; i++) require(serial_try_write(serial, (uint8_t)i), "TX accepts ring plus two hardware slots");
    serial_get_snapshot(serial, &state);
    require(state.tx_buffered == 63 && state.tx_in_flight == 2, "TX ring separate from UDR and shift register");
    require(!serial_try_write(serial, 65), "full TX applies backpressure");
    require(serial_host_receive(serial, output, sizeof(output)) == 0, "TX unavailable before wire completion");
    writer = start_operation(&operation, serial, 0, 65);
    require(WaitForSingleObject(writer, 0) == WAIT_TIMEOUT, "write waits while TX full");
    serial_advance(serial, frame);
    join_operation(writer, &operation);
    require(operation.result, "write completes after interrupt frees slot");
    serial_advance(serial, frame * 65);
    require(serial_host_receive(serial, output, sizeof(output)) == 66, "all queued TX bytes delivered");
    for(i = 0; i < 66; i++) require(output[i] == i, "TX order survives backpressure");
    require(serial_flush(serial), "flush completes after final stop bit");
    serial_destroy(serial);
}

static void test_full_duplex_and_flush(void)
{
    SERIAL_SIM *serial = make_serial(9600, 0);
    ASYNC_OPERATION operation;
    HANDLE flusher;
    uint8_t input = 0xff;
    uint8_t output;
    uint64_t frame = serial_avr_frame_ns(9600);
    serial_host_send(serial, &input, 1);
    require(serial_write(serial, 0x80), "queue high-bit TX byte");
    serial_advance(serial, frame - 1);
    flusher = start_operation(&operation, serial, 1, 0);
    require(WaitForSingleObject(flusher, 0) == WAIT_TIMEOUT, "flush waits for final stop bit");
    serial_advance(serial, 1);
    join_operation(flusher, &operation);
    require(operation.result, "flush reports completed TX");
    serial_advance(serial, serial_host_frame_ns(9600));
    require(serial_read(serial) == 255, "RX proceeds independently of TX");
    require(serial_host_receive(serial, &output, 1) == 1 && output == 128, "host receives exact TX byte");
    serial_destroy(serial);
}

static void test_baud_and_mismatch(void)
{
    SERIAL_SIM *serial = make_serial(115200, 0);
    SERIAL_SNAPSHOT state;
    uint8_t input = 0xaa;
    uint8_t output;
    require(serial_avr_frame_ns(115200) == 85000, "AVR U2X divider at 115200");
    require(serial_avr_frame_ns(57600) == 170000, "AVR 57600 bootloader exception");
    require(!serial_set_host_baud(serial, 0), "reject invalid baud rate");
    serial_set_host_baud(serial, 9600);
    serial_host_send(serial, &input, 1);
    serial_write(serial, 0xbb);
    serial_advance(serial, 1000000000ULL);
    serial_get_snapshot(serial, &state);
    require(serial_read(serial) == -1 && serial_host_receive(serial, &output, 1) == 0,
            "large baud mismatch drops decoded frames");
    require(state.framing_errors == 2, "baud mismatch counted in both directions");
    serial_set_host_baud(serial, 115200);
    input = 0xcc;
    serial_host_send(serial, &input, 1);
    serial_write(serial, 0xdd);
    serial_advance(serial, 1000000000ULL);
    require(serial_read(serial) == 0xcc && serial_host_receive(serial, &output, 1) == 1 && output == 0xdd,
            "matching baud restores full duplex");
    serial_destroy(serial);
}

static void test_close_cancels_waiters(void)
{
    SERIAL_SIM *serial = make_serial(115200, 0);
    SERIAL_SNAPSHOT state;
    ASYNC_OPERATION write_operation, flush_operation;
    HANDLE writer, flusher;
    unsigned i;
    for(i = 0; i < 65; i++) require(serial_try_write(serial, 0), "fill TX for close test");
    writer = start_operation(&write_operation, serial, 0, 1);
    flusher = start_operation(&flush_operation, serial, 1, 0);
    serial_close(serial);
    join_operation(writer, &write_operation);
    join_operation(flusher, &flush_operation);
    require(!write_operation.result && !flush_operation.result, "canceled write and flush report close");
    serial_get_snapshot(serial, &state);
    require(state.closed && !serial_start_worker(serial), "closed UART cannot restart");
    serial_destroy(serial);
}

static void test_worker_preload_and_host_queues(void)
{
    SERIAL_SIM *serial = make_serial(115200, 0);
    SERIAL_SNAPSHOT state;
    uint8_t input[80];
    uint8_t output[1024];
    uint8_t value = 42;
    size_t count = 0;
    unsigned i;
    serial_host_send(serial, &value, 1);
    serial_advance(serial, 1000000000ULL);
    require(serial_start_worker(serial), "manual clock can start UART worker");
    require(!serial_advance(serial, 1), "manual clock cannot race UART worker");
    require(serial_read(serial) == 42, "worker startup preserves preloaded RX");
    for(i = 0; i < 80; i++) input[i] = (uint8_t)i;
    serial_host_send(serial, input, sizeof(input));
    for(i = 0; i < sizeof(output); i++)
        require(serial_write(serial, (uint8_t)i), "worker drains TX while VM writes");
    require(serial_flush(serial), "worker drains final TX frame");
    /* Small reads also exercise the host queue independently of MCU SRAM. */
    while(count < sizeof(output)) {
        size_t capacity = sizeof(output) - count < 7 ? sizeof(output) - count : 7;
        size_t chunk = serial_host_receive(serial, output + count, capacity);
        require(chunk != 0, "remaining host bytes can be drained in chunks");
        count += chunk;
    }
    require(count == sizeof(output), "host output queue retains complete transmission");
    for(i = 0; i < sizeof(output); i++) require(output[i] == (uint8_t)i, "worker preserves every binary value");
    serial_get_snapshot(serial, &state);
    require(state.rx_received == 64 && state.rx_dropped == 17, "RX interrupts continue during TX backpressure");
    for(i = 0; i < 63; i++) require(serial_read(serial) == (int)i, "threaded RX oldest-byte order");
    serial_destroy(serial);
}

int main(void)
{
    test_read_and_timing();
    test_rx_overflow_and_wraparound();
    test_host_queue_order();
    test_tx_backpressure();
    test_full_duplex_and_flush();
    test_baud_and_mismatch();
    test_close_cancels_waiters();
    test_worker_preload_and_host_queues();
    puts("Serial simulation tests passed");
    return 0;
}
