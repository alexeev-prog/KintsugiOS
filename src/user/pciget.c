/* pciget - enumerate PCI devices through the kernel discovery syscall.
 * Read-only, bounded output: vendor/device IDs, class, IRQ and BARs. */
#include "desktopabi.h"
#include "runtime.h"

static void print(const char* text) {
    unsigned n = 0;
    while (text[n]) {
        ++n;
    }
    write_all(1, text, n);
}

static void print_hex(u32 value, int digits) {
    static const char hex[] = "0123456789ABCDEF";
    char buffer[16];
    for (int i = 0; i < digits; ++i) {
        buffer[i] = hex[(value >> (4 * (digits - 1 - i))) & 15];
    }
    write_all(1, buffer, (unsigned)digits);
}

static void print_dec(u32 value) {
    char buffer[16];
    int n = 0;
    if (!value) {
        write_all(1, "0", 1);
        return;
    }
    while (value && n < 15) {
        buffer[n++] = (char)('0' + value % 10);
        value /= 10;
    }
    while (n) {
        write_all(1, &buffer[--n], 1);
    }
}

int main(void) {
    kos_pci_device devices[64];
    int count = (int)syscall(KOS_SYS_PCI, (u32)devices, 64, 0, 0);
    if (count < 0) {
        print("pciget: enumeration failed\n");
        return 1;
    }
    if (!count) {
        print("pciget: no PCI devices found\n");
        return 0;
    }
    print("BUS SLOT FN  VENDOR DEVICE CLASS  IRQ  BAR0       BAR1       BAR2\n");
    for (int i = 0; i < count && i < 64; ++i) {
        const kos_pci_device* d = &devices[i];
        print_dec(d->bus);
        print("  ");
        print_dec(d->slot);
        print("  ");
        print_dec(d->function);
        print("  ");
        print_hex(d->vendor, 4);
        print("  ");
        print_hex(d->device, 4);
        print("  ");
        print_hex(d->class_code, 6);
        print("  ");
        print_dec(d->irq);
        print("  ");
        print_hex(d->bar[0], 8);
        print(" ");
        print_hex(d->bar[1], 8);
        print(" ");
        print_hex(d->bar[2], 8);
        print("\n");
    }
    return 0;
}
