#ifndef KERNEL_DRIVERS_PCI_H
#define KERNEL_DRIVERS_PCI_H

#include "../kklibc/ctypes.h"
#include "../../user/desktopabi.h"

/* PCI local-bus configuration space via mechanism #1.
 * Enumeration is bounded (256 buses x 32 slots x 8 functions = 65536 probes)
 * and read-only: this is a discovery service, not a reconfiguration tool. */
int pci_scan(kos_pci_device* out, int capacity);
int pci_count(void);
void pci_log(void);

#endif
