#include "isr.h"

#include "../drivers/keyboard.h"
#include "../drivers/lowlevel_io.h"
#include "../drivers/screen.h"
#include "../kernel/log.h"
#include "../kklibc/stdio.h"
#include "../kklibc/stdlib.h"
#include "../user/process.h"
#include "apic.h"
#include "idt.h"
#include "timer.h"

isr_t interrupt_handlers[256];

/* Мы не можем сделать это с помощью цикла, потому
 * что нам нужен адрес имен функций */
void isr_install() {
    set_idt_gate(0, (u32)isr0);
    set_idt_gate(1, (u32)isr1);
    set_idt_gate(2, (u32)isr2);
    set_idt_gate(3, (u32)isr3);
    set_idt_gate(4, (u32)isr4);
    set_idt_gate(5, (u32)isr5);
    set_idt_gate(6, (u32)isr6);
    set_idt_gate(7, (u32)isr7);
    set_idt_gate(8, (u32)isr8);
    set_idt_gate(9, (u32)isr9);
    set_idt_gate(10, (u32)isr10);
    set_idt_gate(11, (u32)isr11);
    set_idt_gate(12, (u32)isr12);
    set_idt_gate(13, (u32)isr13);
    set_idt_gate(14, (u32)isr14);
    set_idt_gate(15, (u32)isr15);
    set_idt_gate(16, (u32)isr16);
    set_idt_gate(17, (u32)isr17);
    set_idt_gate(18, (u32)isr18);
    set_idt_gate(19, (u32)isr19);
    set_idt_gate(20, (u32)isr20);
    set_idt_gate(21, (u32)isr21);
    set_idt_gate(22, (u32)isr22);
    set_idt_gate(23, (u32)isr23);
    set_idt_gate(24, (u32)isr24);
    set_idt_gate(25, (u32)isr25);
    set_idt_gate(26, (u32)isr26);
    set_idt_gate(27, (u32)isr27);
    set_idt_gate(28, (u32)isr28);
    set_idt_gate(29, (u32)isr29);
    set_idt_gate(30, (u32)isr30);
    set_idt_gate(31, (u32)isr31);

    // Ремап PIC
    port_byte_out(0x20, 0x11);
    port_byte_out(0xA0, 0x11);
    port_byte_out(0x21, 0x20);
    port_byte_out(0xA1, 0x28);
    port_byte_out(0x21, 0x04);
    port_byte_out(0xA1, 0x02);
    port_byte_out(0x21, 0x01);
    port_byte_out(0xA1, 0x01);
    port_byte_out(0x21, 0x0);
    port_byte_out(0xA1, 0x0);

    // Установка IRQ
    set_idt_gate(32, (u32)irq0);
    set_idt_gate(33, (u32)irq1);
    set_idt_gate(34, (u32)irq2);
    set_idt_gate(35, (u32)irq3);
    set_idt_gate(36, (u32)irq4);
    set_idt_gate(37, (u32)irq5);
    set_idt_gate(38, (u32)irq6);
    set_idt_gate(39, (u32)irq7);
    set_idt_gate(40, (u32)irq8);
    set_idt_gate(41, (u32)irq9);
    set_idt_gate(42, (u32)irq10);
    set_idt_gate(43, (u32)irq11);
    set_idt_gate(44, (u32)irq12);
    set_idt_gate(45, (u32)irq13);
    set_idt_gate(46, (u32)irq14);
    set_idt_gate(47, (u32)irq15);
    /* Dedicated vector for the local APIC timer (when enabled). */
    set_idt_gate(48, (u32)irq0);

    set_idt();    // Загрузка через ассембер
}

/* Чтобы напечатать сообщение, определяющее каждое исключение */
char* exception_messages[] = { "Division By Zero",
                               "Debug",
                               "Non Maskable Interrupt",
                               "Breakpoint",
                               "Into Detected Overflow",
                               "Out of Bounds",
                               "Invalid Opcode",
                               "No Coprocessor",

                               "Double Fault",
                               "Coprocessor Segment Overrun",
                               "Bad TSS",
                               "Segment Not Present",
                               "Stack Fault",
                               "General Protection Fault",
                               "Page Fault",
                               "Unknown Interrupt",

                               "Coprocessor Fault",
                               "Alignment Check",
                               "Machine Check",
                               "Reserved",
                               "Reserved",
                               "Reserved",
                               "Reserved",
                               "Reserved",

                               "Reserved",
                               "Reserved",
                               "Reserved",
                               "Reserved",
                               "Reserved",
                               "Reserved",
                               "Reserved",
                               "Reserved" };

void isr_handler(registers_t r) {
    if ((r.cs & 3) == 3 && process_active() && r.int_no != 2 && r.int_no != 8 && r.int_no != 18) {
        char report[160];
        u32 address;
        __asm__ volatile("mov %%cr2, %0" : "=r"(address));
        snprintf(
            report,
            sizeof(report),
            "[FAULT] vector=%u error=%x eip=%x cs=%x cr2=%x\n",
            r.int_no,
            r.err_code,
            r.eip,
            r.cs,
            address);
        log_write(report);
        printf("User fault: vector=%u eip=%x\n", r.int_no, r.eip);
        process_exit(128 + r.int_no);
    }
    panic(r.int_no < 32 ? exception_messages[r.int_no] : "Unknown exception", &r);
}

void register_interrupt_handler(u8 n, isr_t handler) {
    interrupt_handlers[n] = handler;
}

void irq_handler(registers_t r) {
    int apic_tick = apic_active() && r.int_no == 48;
    if (apic_tick) {
        /* LAPIC timer owns vector 48: acknowledge it in the LAPIC, not the PIC. */
        apic_eoi();
    } else {
        if (r.int_no >= 40) {
            port_byte_out(0xA0, 0x20); /* slave */
        }
        port_byte_out(0x20, 0x20); /* master */
    }

    /* Обрабатывание прерывание более модульным способом */
    if (interrupt_handlers[r.int_no] != 0) {
        isr_t handler = interrupt_handlers[r.int_no];
        handler(r);
    }
    if ((r.cs & 3) == 3) {
        process_check_interrupt();
    }
    if (r.int_no == IRQ0 || apic_tick) {
        process_tick((r.cs & 3) == 3);
    }
    if (r.int_no == IRQ1 && (r.cs & 3) == 3) {
        process_tick(1);
    }
}

void irq_install() {
    /* IRQ0: таймер */
    init_timer(TIMER_HZ);

    /* IRQ1: клавиатура */
    init_keyboard();
    /* Prefer the local APIC timer for the scheduler tick when available. */
    apic_init();
    __asm__ volatile("sti");
}
