#ifndef MPC328P_SERIAL_SIM_H
#define MPC328P_SERIAL_SIM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SERIAL_BUFFER_SIZE 64
#define SERIAL_BUFFER_CAPACITY 63

typedef struct serial_sim SERIAL_SIM;

typedef struct serial_snapshot {
    uint32_t vm_baud;
    uint32_t host_baud;
    double actual_vm_baud;
    size_t rx_buffered;
    size_t tx_buffered;
    size_t tx_in_flight;
    size_t host_pending;
    uint64_t rx_received;
    uint64_t rx_dropped;
    uint64_t tx_transmitted;
    uint64_t framing_errors;
    int closed;
    int failed;
} SERIAL_SNAPSHOT;

/* Arduino AVR byte-level UART model, with interrupts logically enabled. */
SERIAL_SIM *serial_create(uint32_t vm_baud, int run_worker);
/* Close the port and join VM users before destroying it. */
void serial_destroy(SERIAL_SIM *serial);
int serial_available(SERIAL_SIM *serial); /* Buffered RX bytes; does not consume them. */
int serial_read(SERIAL_SIM *serial); /* Nonblocking: -1 or one byte 0..255. */
int serial_write(SERIAL_SIM *serial, uint8_t value); /* Waits only on full TX. */
int serial_try_write(SERIAL_SIM *serial, uint8_t value);
int serial_flush(SERIAL_SIM *serial);
void serial_close(SERIAL_SIM *serial);

/* Host queues are separate from the MCU's 63-byte RX/TX rings. */
int serial_host_send(SERIAL_SIM *serial, const uint8_t *bytes, size_t count);
size_t serial_host_receive(SERIAL_SIM *serial, uint8_t *bytes, size_t capacity);
int serial_set_host_baud(SERIAL_SIM *serial, uint32_t baud);
void serial_get_snapshot(SERIAL_SIM *serial, SERIAL_SNAPSHOT *snapshot);

/* Manual time is for deterministic tests; it cannot run alongside the worker. */
int serial_start_worker(SERIAL_SIM *serial);
int serial_advance(SERIAL_SIM *serial, uint64_t nanoseconds);
uint64_t serial_avr_frame_ns(uint32_t baud);
uint64_t serial_host_frame_ns(uint32_t baud);

#ifdef __cplusplus
}
#endif
#endif
