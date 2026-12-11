#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <windows.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>
#include "serial_sim.h"

#define CPU_HZ 16000000U
#define NO_DEADLINE UINT64_MAX

typedef struct byte_ring {
    uint8_t bytes[SERIAL_BUFFER_SIZE];
    size_t head;
    size_t tail;
} BYTE_RING;

typedef struct byte_queue {
    uint8_t *bytes;
    size_t capacity;
    size_t head;
    size_t count;
} BYTE_QUEUE;

struct serial_sim {
    CRITICAL_SECTION lock;
    CONDITION_VARIABLE changed;
    HANDLE worker;
    int worker_enabled;
    int closed;
    int failed;
    uint64_t clock_frequency;
    uint64_t clock_origin;
    uint64_t clock_base;
    uint64_t now;
    uint32_t vm_baud;
    uint32_t host_baud;
    uint64_t vm_frame_ns;
    double actual_vm_baud;
    BYTE_RING rx;
    BYTE_RING tx;
    int data_full;
    uint8_t data_byte;
    int tx_active;
    uint8_t tx_byte;
    uint32_t tx_receiver_baud;
    uint64_t tx_deadline;
    BYTE_QUEUE host_input;
    BYTE_QUEUE host_output;
    int host_active;
    uint8_t host_byte;
    uint32_t host_sender_baud;
    uint64_t host_deadline;
    uint64_t rx_received;
    uint64_t rx_dropped;
    uint64_t tx_transmitted;
    uint64_t framing_errors;
};

static int valid_baud(uint32_t baud)
{
    return baud >= 300 && baud <= 2000000;
}

uint64_t serial_avr_frame_ns(uint32_t baud)
{
    uint32_t divider;
    uint32_t prescaler = 8;
    uint64_t clocks;
    if(!valid_baud(baud)) return 0;
    divider = (CPU_HZ / 4 / baud - 1) / 2;
    if(baud == 57600 || divider > 4095) {
        divider = (CPU_HZ / 8 / baud - 1) / 2;
        prescaler = 16;
    }
    clocks = 10ULL * prescaler * (divider + 1);
    return clocks * 1000000000ULL / CPU_HZ;
}

uint64_t serial_host_frame_ns(uint32_t baud)
{
    if(!valid_baud(baud)) return 0;
    return (10000000000ULL + baud / 2) / baud;
}

static size_t ring_size(const BYTE_RING *ring)
{
    return (ring->head + SERIAL_BUFFER_SIZE - ring->tail) % SERIAL_BUFFER_SIZE;
}

static int ring_empty(const BYTE_RING *ring)
{
    return ring->head == ring->tail;
}

static int ring_full(const BYTE_RING *ring)
{
    return (ring->head + 1) % SERIAL_BUFFER_SIZE == ring->tail;
}

static void ring_push(BYTE_RING *ring, uint8_t value)
{
    ring->bytes[ring->head] = value;
    ring->head = (ring->head + 1) % SERIAL_BUFFER_SIZE;
}

static uint8_t ring_pop(BYTE_RING *ring)
{
    uint8_t value = ring->bytes[ring->tail];
    ring->tail = (ring->tail + 1) % SERIAL_BUFFER_SIZE;
    return value;
}

static int queue_append(BYTE_QUEUE *queue, const uint8_t *bytes, size_t count)
{
    size_t needed;
    size_t capacity;
    size_t first;
    uint8_t *expanded;
    if(!count) return 1;
    if(count > SIZE_MAX - queue->count) return 0;
    needed = queue->count + count;
    if(needed > queue->capacity) {
        capacity = queue->capacity ? queue->capacity : 256;
        while(capacity < needed) {
            if(capacity > SIZE_MAX / 2) { capacity = needed; break; }
            capacity *= 2;
        }
        expanded = malloc(capacity);
        if(!expanded) return 0;
        first = queue->capacity - queue->head;
        if(first > queue->count) first = queue->count;
        if(first) memcpy(expanded, queue->bytes + queue->head, first);
        if(queue->count > first) memcpy(expanded + first, queue->bytes, queue->count - first);
        free(queue->bytes);
        queue->bytes = expanded;
        queue->capacity = capacity;
        queue->head = 0;
    }
    first = queue->capacity - (queue->head + queue->count) % queue->capacity;
    if(first > count) first = count;
    memcpy(queue->bytes + (queue->head + queue->count) % queue->capacity, bytes, first);
    if(count > first) memcpy(queue->bytes, bytes + first, count - first);
    queue->count += count;
    return 1;
}

static size_t queue_read(BYTE_QUEUE *queue, uint8_t *bytes, size_t capacity)
{
    size_t count = queue->count < capacity ? queue->count : capacity;
    size_t first;
    if(!count) return 0;
    first = queue->capacity - queue->head;
    if(first > count) first = count;
    memcpy(bytes, queue->bytes + queue->head, first);
    if(count > first) memcpy(bytes + first, queue->bytes, count - first);
    queue->head = (queue->head + count) % queue->capacity;
    queue->count -= count;
    if(!queue->count) queue->head = 0;
    return count;
}

static void transport_failed(SERIAL_SIM *serial)
{
    serial->failed = 1;
    serial->closed = 1;
    WakeAllConditionVariable(&serial->changed);
}

static int decodable(SERIAL_SIM *serial, uint32_t host_baud)
{
    double error = serial->actual_vm_baud / host_baud - 1.0;
    /* Byte-level approximation; electrical corruption is not simulated. */
    return error > -0.05 && error < 0.05;
}

static void service_tx(SERIAL_SIM *serial)
{
    /* UDR and the shift register are separate from the software TX ring. */
    if(!serial->tx_active && serial->data_full) {
        serial->tx_byte = serial->data_byte;
        serial->data_full = 0;
        serial->tx_active = 1;
        serial->tx_receiver_baud = serial->host_baud;
        serial->tx_deadline = serial->now + serial->vm_frame_ns;
    }
    if(!serial->data_full && !ring_empty(&serial->tx)) {
        serial->data_byte = ring_pop(&serial->tx);
        serial->data_full = 1;
    }
}

static void start_host_frame(SERIAL_SIM *serial)
{
    if(serial->host_active || !serial->host_input.count) return;
    queue_read(&serial->host_input, &serial->host_byte, 1);
    serial->host_active = 1;
    serial->host_sender_baud = serial->host_baud;
    serial->host_deadline = serial->now + serial_host_frame_ns(serial->host_sender_baud);
}

static uint64_t next_deadline(SERIAL_SIM *serial)
{
    uint64_t tx = serial->tx_active ? serial->tx_deadline : NO_DEADLINE;
    uint64_t rx = serial->host_active ? serial->host_deadline : NO_DEADLINE;
    return tx < rx ? tx : rx;
}

static void pump_until(SERIAL_SIM *serial, uint64_t target)
{
    int tx_progress = 0;
    for(;;) {
        uint64_t event = next_deadline(serial);
        if(event > target || event == NO_DEADLINE || serial->closed) break;
        serial->now = event;
        if(serial->tx_active && serial->tx_deadline == event) {
            tx_progress = 1;
            serial->tx_transmitted++;
            if(decodable(serial, serial->tx_receiver_baud)) {
                if(!queue_append(&serial->host_output, &serial->tx_byte, 1)) {
                    transport_failed(serial);
                    break;
                }
            }
            else serial->framing_errors++;
            serial->tx_active = 0;
            service_tx(serial);
        }
        if(serial->host_active && serial->host_deadline == event) {
            if(!decodable(serial, serial->host_sender_baud)) serial->framing_errors++;
            else if(ring_full(&serial->rx)) serial->rx_dropped++;
            else {
                ring_push(&serial->rx, serial->host_byte);
                serial->rx_received++;
            }
            serial->host_active = 0;
            start_host_frame(serial);
        }
    }
    serial->now = target;
    if(tx_progress) WakeAllConditionVariable(&serial->changed);
}

static uint64_t clock_now(void)
{
    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);
    return (uint64_t)ticks.QuadPart;
}

static void sync_clock(SERIAL_SIM *serial)
{
    uint64_t ticks;
    uint64_t elapsed;
    if(!serial->worker_enabled || serial->closed) return;
    ticks = clock_now() - serial->clock_origin;
    elapsed = ticks / serial->clock_frequency * 1000000000ULL +
              ticks % serial->clock_frequency * 1000000000ULL / serial->clock_frequency;
    if(elapsed >= UINT64_MAX - serial->clock_base) {
        transport_failed(serial);
        return;
    }
    pump_until(serial, serial->clock_base + elapsed);
}

static unsigned __stdcall worker_main(void *argument)
{
    SERIAL_SIM *serial = argument;
    EnterCriticalSection(&serial->lock);
    while(!serial->closed) {
        uint64_t deadline;
        DWORD timeout;
        sync_clock(serial);
        if(serial->closed) break;
        deadline = next_deadline(serial);
        if(deadline == NO_DEADLINE) timeout = INFINITE;
        else {
            /* Windows may wake late. pump_until processes all elapsed frames
               at their original deadlines so wire timing does not drift. */
            uint64_t milliseconds = (deadline - serial->now + 999999) / 1000000;
            timeout = milliseconds < INFINITE ? (DWORD)milliseconds : INFINITE - 1;
        }
        SleepConditionVariableCS(&serial->changed, &serial->lock, timeout);
    }
    LeaveCriticalSection(&serial->lock);
    return 0;
}

SERIAL_SIM *serial_create(uint32_t vm_baud, int run_worker)
{
    SERIAL_SIM *serial;
    LARGE_INTEGER frequency;
    if(!valid_baud(vm_baud) || !QueryPerformanceFrequency(&frequency)) return NULL;
    serial = calloc(1, sizeof(*serial));
    if(!serial) return NULL;
    InitializeCriticalSection(&serial->lock);
    InitializeConditionVariable(&serial->changed);
    serial->clock_frequency = (uint64_t)frequency.QuadPart;
    serial->vm_baud = serial->host_baud = vm_baud;
    serial->vm_frame_ns = serial_avr_frame_ns(vm_baud);
    serial->actual_vm_baud = 10000000000.0 / serial->vm_frame_ns;
    if(run_worker && !serial_start_worker(serial)) {
        serial_destroy(serial);
        return NULL;
    }
    return serial;
}

void serial_destroy(SERIAL_SIM *serial)
{
    if(!serial) return;
    serial_close(serial);
    if(serial->worker) {
        WaitForSingleObject(serial->worker, INFINITE);
        CloseHandle(serial->worker);
    }
    DeleteCriticalSection(&serial->lock);
    free(serial->host_input.bytes);
    free(serial->host_output.bytes);
    free(serial);
}

int serial_available(SERIAL_SIM *serial)
{
    int count;
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    count = (int)ring_size(&serial->rx);
    LeaveCriticalSection(&serial->lock);
    return count;
}

int serial_read(SERIAL_SIM *serial)
{
    int value;
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    value = ring_empty(&serial->rx) ? -1 : ring_pop(&serial->rx);
    LeaveCriticalSection(&serial->lock);
    return value;
}

static int can_write(SERIAL_SIM *serial)
{
    return (ring_empty(&serial->tx) && !serial->data_full) || !ring_full(&serial->tx);
}

static void enqueue_tx(SERIAL_SIM *serial, uint8_t value)
{
    if(ring_empty(&serial->tx) && !serial->data_full) {
        serial->data_byte = value;
        serial->data_full = 1;
    }
    else ring_push(&serial->tx, value);
    service_tx(serial);
    WakeAllConditionVariable(&serial->changed);
}

int serial_write(SERIAL_SIM *serial, uint8_t value)
{
    int result = 0;
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    while(!serial->closed && !can_write(serial))
        SleepConditionVariableCS(&serial->changed, &serial->lock, INFINITE);
    if(!serial->closed) {
        sync_clock(serial);
        if(!serial->closed) {
            enqueue_tx(serial, value);
            result = 1;
        }
    }
    LeaveCriticalSection(&serial->lock);
    return result;
}

int serial_try_write(SERIAL_SIM *serial, uint8_t value)
{
    int result = 0;
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    if(!serial->closed && can_write(serial)) {
        enqueue_tx(serial, value);
        result = 1;
    }
    LeaveCriticalSection(&serial->lock);
    return result;
}

int serial_flush(SERIAL_SIM *serial)
{
    int result;
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    while(!serial->closed && (!ring_empty(&serial->tx) || serial->data_full || serial->tx_active))
        SleepConditionVariableCS(&serial->changed, &serial->lock, INFINITE);
    result = !serial->closed;
    LeaveCriticalSection(&serial->lock);
    return result;
}

void serial_close(SERIAL_SIM *serial)
{
    if(!serial) return;
    EnterCriticalSection(&serial->lock);
    serial->closed = 1;
    WakeAllConditionVariable(&serial->changed);
    LeaveCriticalSection(&serial->lock);
}

int serial_host_send(SERIAL_SIM *serial, const uint8_t *bytes, size_t count)
{
    int result = 0;
    if(count && !bytes) return 0;
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    if(!serial->closed) {
        if(queue_append(&serial->host_input, bytes, count)) {
            start_host_frame(serial);
            WakeAllConditionVariable(&serial->changed);
            result = 1;
        }
        else transport_failed(serial);
    }
    LeaveCriticalSection(&serial->lock);
    return result;
}

size_t serial_host_receive(SERIAL_SIM *serial, uint8_t *bytes, size_t capacity)
{
    size_t result;
    if(capacity && !bytes) return 0;
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    result = queue_read(&serial->host_output, bytes, capacity);
    LeaveCriticalSection(&serial->lock);
    return result;
}

int serial_set_host_baud(SERIAL_SIM *serial, uint32_t baud)
{
    if(!valid_baud(baud)) return 0;
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    serial->host_baud = baud;
    WakeAllConditionVariable(&serial->changed);
    LeaveCriticalSection(&serial->lock);
    return 1;
}

void serial_get_snapshot(SERIAL_SIM *serial, SERIAL_SNAPSHOT *snapshot)
{
    EnterCriticalSection(&serial->lock);
    sync_clock(serial);
    snapshot->vm_baud = serial->vm_baud;
    snapshot->host_baud = serial->host_baud;
    snapshot->actual_vm_baud = serial->actual_vm_baud;
    snapshot->rx_buffered = ring_size(&serial->rx);
    snapshot->tx_buffered = ring_size(&serial->tx);
    snapshot->tx_in_flight = serial->tx_active + serial->data_full;
    snapshot->host_pending = serial->host_input.count + serial->host_active;
    snapshot->rx_received = serial->rx_received;
    snapshot->rx_dropped = serial->rx_dropped;
    snapshot->tx_transmitted = serial->tx_transmitted;
    snapshot->framing_errors = serial->framing_errors;
    snapshot->closed = serial->closed;
    snapshot->failed = serial->failed;
    LeaveCriticalSection(&serial->lock);
}

int serial_start_worker(SERIAL_SIM *serial)
{
    int result = 0;
    EnterCriticalSection(&serial->lock);
    if(!serial->closed) {
        if(serial->worker_enabled) result = 1;
        else {
            serial->clock_origin = clock_now();
            serial->clock_base = serial->now;
            serial->worker_enabled = 1;
            serial->worker = (HANDLE)_beginthreadex(NULL, 0, worker_main, serial, 0, NULL);
            if(serial->worker) result = 1;
            else serial->worker_enabled = 0;
        }
    }
    LeaveCriticalSection(&serial->lock);
    return result;
}

int serial_advance(SERIAL_SIM *serial, uint64_t nanoseconds)
{
    int result = 0;
    EnterCriticalSection(&serial->lock);
    if(!serial->worker_enabled && !serial->closed && nanoseconds < UINT64_MAX - serial->now) {
        pump_until(serial, serial->now + nanoseconds);
        result = !serial->failed;
    }
    LeaveCriticalSection(&serial->lock);
    return result;
}
