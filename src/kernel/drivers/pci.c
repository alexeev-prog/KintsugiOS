#include "pci.h"

#include "../kernel/log.h"
#include "lowlevel_io.h"

#define PCI_CONFIG_ADDRESS 0xcf8u
#define PCI_CONFIG_DATA 0xcfcu
#define PCI_ENABLE (1u << 31)

static int device_count;

static void pci_write(u32 bus, u32 slot, u32 function, u32 offset, u32 value) {
    u32 address = PCI_ENABLE | (bus << 16) | (slot << 11) | (function << 8) | (offset & 0xfcu);
    port_dword_out(PCI_CONFIG_ADDRESS, address);
    port_dword_out(PCI_CONFIG_DATA, value);
}

static u32 pci_read(u32 bus, u32 slot, u32 function, u32 offset) {
    u32 address = PCI_ENABLE | (bus << 16) | (slot << 11) | (function << 8) | (offset & 0xfcu);
    port_dword_out(PCI_CONFIG_ADDRESS, address);
    return port_dword_in(PCI_CONFIG_DATA);
}

/* A missing device returns all-ones. Multi-function devices are detected by
 * bit 7 of the header type in function 0. */
static int pci_probe(u32 bus, u32 slot, u32 function, kos_pci_device* out) {
    u32 vendor_device = pci_read(bus, slot, function, 0);
    if ((vendor_device & 0xffffu) == 0xffffu || (vendor_device & 0xffffu) == 0) {
        return 0;
    }
    out->vendor = vendor_device & 0xffffu;
    out->device = vendor_device >> 16;
    out->class_code = pci_read(bus, slot, function, 0x08) >> 8;
    out->bus = bus;
    out->slot = slot;
    out->function = function;
    out->irq = pci_read(bus, slot, function, 0x3c) & 0xffu;
    for (u32 i = 0; i < 6; ++i) {
        out->bar[i] = pci_read(bus, slot, function, 0x10 + i * 4);
    }
    return 1;
}

int pci_scan(kos_pci_device* out, int capacity) {
    int count = 0;
    for (u32 bus = 0; bus < 256; ++bus) {
        for (u32 slot = 0; slot < 32; ++slot) {
            kos_pci_device probe;
            if (!pci_probe(bus, slot, 0, &probe)) {
                continue;
            }
            if (count < capacity && out) {
                out[count] = probe;
            }
            ++count;
            /* Bit 7 marks a multi-function device; masking it with 0x7f hid
             * the IDE function of the PIIX south bridge, so bus-master DMA
             * could never find its BAR. */
            /* Header type is the byte at 0x0E; reading 0x0C returned the
             * cache-line size, so every device looked single-function and the
             * IDE function of the south bridge was never enumerated. */
            u32 header_type = (pci_read(bus, slot, 0, 0x0c) >> 16) & 0xffu;
            if (header_type & 0x80u) {
                for (u32 function = 1; function < 8; ++function) {
                    if (!pci_probe(bus, slot, function, &probe)) {
                        continue;
                    }
                    if (count < capacity && out) {
                        out[count] = probe;
                    }
                    ++count;
                }
            }
        }
    }
    device_count = count;
    return count;
}

/* Bus-master DMA stays disabled until bit 2 of the PCI command register is
 * set. Firmware sometimes leaves it clear, and the IDE controller then
 * accepts PRDT/START writes but never moves a byte. */
int pci_enable_bus_master(const kos_pci_device* device) {
    if (!device) {
        return -1;
    }
    u32 command = pci_read(device->bus, device->slot, device->function, 0x04);
    u32 wanted = command | 0x5u; /* I/O space + bus master */
    if (wanted != command) {
        pci_write(device->bus, device->slot, device->function, 0x04, wanted);
    }
    return 0;
}

int pci_count(void) {
    return device_count;
}

void pci_log(void) {
    int count = pci_scan(0, 0);
    log_event("INFO", "pci", "%u device(s) enumerated", (unsigned)count);
}
