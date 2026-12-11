#ifndef MPC328P_SERIAL_MONITOR_H
#define MPC328P_SERIAL_MONITOR_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <stddef.h>
#include "serial_sim.h"

/* Run the native monitor on the calling thread. Closing requests VM shutdown
   and closes the UART so a blocked serial_write() can return. */
int serial_monitor_run(SERIAL_SIM *serial, volatile LONG *stop_requested,
                       volatile LONG *vm_done,
                       void (*status_text)(void *, char *, size_t),
                       void *status_context, const wchar_t *title);

#endif
