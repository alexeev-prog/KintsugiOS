#ifndef KERNEL_DRIVERS_PCI_H
#define KERNEL_DRIVERS_PCI_H

#include "../../user/desktopabi.h"
#include "../kklibc/ctypes.h"

/* PCI local-bus configuration space via mechanism #1.
 * Enumeration is bounded (256 buses x 32 slots x 8 functions = 65536 probes)
 * and read-only: this is a discovery service, not a reconfiguration tool. */
int pci_scan(kos_pci_device* out, int capacity);
/* Enable I/O space and bus mastering for a device (needed for IDE DMA). */
int pci_enable_bus_master(const kos_pci_device* device);
int pci_count(void);
void pci_log(void);

#endif
