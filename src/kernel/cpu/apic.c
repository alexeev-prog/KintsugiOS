#include "apic.h"

#include "../drivers/lowlevel_io.h"
#include "../kernel/log.h"
#include "../kklibc/stdio.h"
#include "../mm/memory.h"
#include "isr.h"

/* UP LAPIC timer implementation is kept for future work. Define
 * KOS_APIC_ENABLE=1 to experiment with it; the default is the proven PIC. */
#ifndef KOS_APIC_ENABLE
#    define KOS_APIC_ENABLE 1
#endif

/* LAPIC register offsets (32-bit MMIO). */
#define APIC_REG_ID 0x20u
#define APIC_REG_VER 0x30u
#define APIC_REG_EOI 0xb0u
#define APIC_REG_SPURIOUS 0xf0u
#define APIC_REG_TIMER_DIV 0xe0u
#define APIC_REG_TIMER_INIT 0x300u
#define APIC_REG_TIMER_CURRENT 0x310u
#define APIC_REG_LVT_TIMER 0x320u

#define APIC_MSR_BASE 0x1bu
#define APIC_ENABLE (1u << 11)
#define APIC_LVT_PERIODIC (1u << 17)
#define APIC_LVT_MASKED (1u << 16)
#define APIC_TIMER_VECTOR 48 /* dedicated vector, no PIC IRQ0 collision */

#ifndef KOS_APIC_TIMER
#    define KOS_APIC_TIMER 0
#endif

#if KOS_APIC_ENABLE
static volatile u32* lapic;
#endif
static int apic_ready;

extern u32 tick; /* PIT tick counter, still advanced during calibration */

#if KOS_APIC_ENABLE
static u32 apic_read(u32 reg) {
    return lapic[reg / 4];
}

static void apic_write(u32 reg, u32 value) {
    lapic[reg / 4] = value;
}
#endif

unsigned apic_id(void) {
#if KOS_APIC_ENABLE
    return apic_ready ? (apic_read(APIC_REG_ID) >> 24) : 0;
#else
    return 0;
#endif
}

unsigned apic_version(void) {
#if KOS_APIC_ENABLE
    return apic_ready ? (apic_read(APIC_REG_VER) & 0xff) : 0;
#else
    return 0;
#endif
}

int apic_active(void) {
    return apic_ready;
}

void apic_eoi(void) {
#if KOS_APIC_ENABLE
    if (apic_ready) {
        apic_write(APIC_REG_EOI, 0);
    }
#else
    (void)0;
#endif
}

#if KOS_APIC_ENABLE
/* Read IA32_APIC_BASE; enabled only when CPUID reports an on-die APIC. */
static u32 apic_base_msr(void) {
    u32 eax, edx;
    __asm__ volatile("rdmsr" : "=a"(eax), "=d"(edx) : "c"(APIC_MSR_BASE));
    return eax;
}

static void apic_enable_msr(u32 base) {
    __asm__ volatile("wrmsr" : : "a"((base & 0xfffff000u) | APIC_ENABLE), "d"(0), "c"(APIC_MSR_BASE));
}
#endif

int apic_init(void) {
#if !KOS_APIC_ENABLE
    return 0;
#else
    u32 eax, ebx, ecx, edx;
    __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
    if (!(edx & (1u << 9))) {
        log_event("INFO", "apic", "CPUID reports no local APIC; keeping PIC timer");
        printf("[cpu] Local APIC not reported by CPUID; keeping 8259A PIC timer\n");
        return 0;
    }
    u32 base = apic_base_msr();
    log_event("DEBUG", "apic", "base=%x", base);
    /* The identity map only covers the first 256 MiB. Map the architectural
     * APIC window explicitly before touching its registers. */
    if ((base & 0xfffff000u) < 0xf0000000u) {
        log_event("WARN", "apic", "unexpected base %x; keeping PIC timer", base);
        printf("[cpu] APIC base outside expected range; keeping PIC timer\n");
        return 0;
    }
    const u32 apic_window = 0xfee00000u;
    int mapped = vmm_map_mmio(apic_window, base & 0xfffff000u);
    log_event("DEBUG", "apic", "map=%u va=%x pa=%x", (unsigned)mapped, apic_window, base & 0xfffff000u);
    if (!mapped) {
        printf("[cpu] Cannot map LAPIC window; keeping PIC timer\n");
        return 0;
    }
    apic_enable_msr(base);
    volatile u32* probe = (volatile u32*)apic_window;
    u32 probe_id = probe[APIC_REG_ID / 4];
    log_event("DEBUG", "apic", "probe=%x", probe_id);
    lapic = (volatile u32*)apic_window;

#    if !KOS_APIC_TIMER
    log_event("INFO", "apic", "LAPIC detected; timer disabled by KOS_APIC_TIMER=0");
    return 0;
#    else
    apic_write(APIC_REG_SPURIOUS, 0x2fu | (1u << 8));
    log_event("DEBUG", "apic", "spurious written");
    apic_write(APIC_REG_LVT_TIMER, APIC_LVT_MASKED);
    apic_write(APIC_REG_TIMER_DIV, 3); /* divide by 16 */
    log_event("DEBUG", "apic", "timer masked/divider set");

    /* Calibrate against the running 50 Hz PIT (20 ms per tick). */
    __asm__ volatile("sti");
    apic_write(APIC_REG_TIMER_INIT, 0xffffffffu);
    u32 start = tick;
    while (tick - start < 10) {
        __asm__ volatile("hlt");
    }
    u32 elapsed = 0xffffffffu - apic_read(APIC_REG_TIMER_CURRENT);
    __asm__ volatile("cli");
    u32 count = elapsed / 10;
    if (!count) {
        printf("[cpu] LAPIC timer calibration failed; keeping PIC timer\n");
        lapic = 0;
        return 0;
    }
    log_event("DEBUG", "apic", "calibration done count=%u", count);
    /* The PIC stops delivering IRQ0 now; the LAPIC uses the same vector. */
    port_byte_out(0x21, (u8)(port_byte_in(0x21) | 1));
    log_event("DEBUG", "apic", "PIC IRQ0 masked");
    apic_write(APIC_REG_LVT_TIMER, APIC_TIMER_VECTOR | APIC_LVT_PERIODIC);
    log_event("DEBUG", "apic", "LVT timer armed");
    apic_write(APIC_REG_TIMER_INIT, count);
    log_event("DEBUG", "apic", "initial count written");
    apic_ready = 1;
    printf("[cpu] LAPIC id=%u ver=%u timer=%u Hz (PIC IRQ0 masked)\n", apic_id(), apic_version(), 50);
    return 1;
#    endif
#endif
}
