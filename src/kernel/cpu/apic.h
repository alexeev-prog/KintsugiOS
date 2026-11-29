#ifndef KERNEL_CPU_APIC_H
#define KERNEL_CPU_APIC_H

/* Local APIC support (UP-first integration).
 *
 * The legacy 8259A PIC remains the fallback and continues to own every IRQ
 * except the scheduler tick. When a local APIC is present and calibrated, its
 * timer takes over IRQ0's vector so the kernel gets a 50 Hz tick from the
 * LAPIC instead of the PIT, while the PIT is still used for calibration and
 * audio. This is deliberately single-CPU: scheduler globals are not locked. */

int apic_init(void);   /* returns 1 when the LAPIC timer owns vector 32 */
void apic_eoi(void);
int apic_active(void);
unsigned apic_id(void);
unsigned apic_version(void);

#endif
