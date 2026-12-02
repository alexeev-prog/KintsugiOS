/* KDBG - ring-3 debug console.
 *
 * Three views share the public diagnostic ABI:
 *   Processes  - live process tree with pid/ppid/state/ticks/heap/fds/uid,
 *                selection, per-process details and a terminate action.
 *   Kernel log - the in-memory kernel journal read through syscall 17,
 *                scrollable by line and tinted by severity.
 *   System     - desktop, framebuffer, memory, disk, PCI and clock snapshot.
 *
 * The program never touches kernel memory directly; it is a debugging aid
 * that works on a live system without a serial console.
 */
#include "desktopabi.h"
#include "ktuilib.h"
#include "posix.h"
#include "runtime.h"
#include "sysabi.h"

#define PROC_MAX 16
#define PROC_VISIBLE 15
#define LOG_CAP 32768
#define LOG_LINES_MAX 1024
#define LOG_VISIBLE 18

static int tab;
static kos_process_info procs[PROC_MAX];
static int proc_count;
static int order[PROC_MAX], levels[PROC_MAX], order_count;
static unsigned char seen[PROC_MAX];
static u32 selected, top;
static char log_buffer[LOG_CAP];
static u32 log_length, log_top, log_lines;
static u32 line_start[LOG_LINES_MAX];
static const char* status = "Tab switch | 1-3 view | R refresh | Q quit";

static const char* const tab_labels[] = { "Processes", "Kernel log", "System" };

static void walk_children(u32 parent, int level) {
    for (int i = 0; i < proc_count; ++i) {
        if (seen[i] || procs[i].parent != parent) {
            continue;
        }
        seen[i] = 1;
        order[order_count] = i;
        levels[order_count] = level;
        ++order_count;
        walk_children(procs[i].pid, level + 1);
    }
}

static void fetch_processes(void) {
    u32 keep_pid = 0;
    if (order_count && selected < (u32)order_count) {
        keep_pid = procs[order[selected]].pid;
    }
    proc_count = syscall(16, (u32)procs, PROC_MAX, 0, 0);
    if (proc_count < 0) {
        proc_count = 0;
    }
    order_count = 0;
    memset(seen, 0, sizeof(seen));
    walk_children(0, 0);
    /* Orphans and cycles still get a row at the root level. */
    for (int i = 0; i < proc_count; ++i) {
        if (seen[i]) {
            continue;
        }
        seen[i] = 1;
        order[order_count] = i;
        levels[order_count] = 0;
        ++order_count;
        walk_children(procs[i].pid, 1);
    }
    selected = 0;
    if (keep_pid) {
        for (int i = 0; i < order_count; ++i) {
            if (procs[order[i]].pid == keep_pid) {
                selected = (u32)i;
                break;
            }
        }
    }
    tui_list_key(0, &selected, &top, (u32)order_count, PROC_VISIBLE);
}

static void load_log(void) {
    log_length = 0;
    while (log_length < LOG_CAP) {
        u32 chunk = LOG_CAP - log_length;
        if (chunk > 4096) {
            chunk = 4096;
        }
        int got = syscall(17, log_length, (u32)(log_buffer + log_length), chunk, 0);
        if (got <= 0) {
            break;
        }
        log_length += (u32)got;
    }
    log_lines = 0;
    for (u32 i = 0; i < log_length && log_lines < LOG_LINES_MAX; ++i) {
        if (i == 0 || log_buffer[i - 1] == '\n') {
            line_start[log_lines++] = i;
        }
    }
    if (log_lines <= LOG_VISIBLE) {
        log_top = 0;
    } else if (log_top + LOG_VISIBLE > log_lines) {
        log_top = log_lines - LOG_VISIBLE;
    }
}

static void log_line(u32 index, char* out, u32 capacity) {
    if (index >= log_lines || capacity < 2) {
        if (capacity) {
            out[0] = 0;
        }
        return;
    }
    u32 start = line_start[index];
    u32 end = index + 1 < log_lines ? line_start[index + 1] : log_length;
    u32 length = 0;
    while (start + length < end && log_buffer[start + length] != '\n' && length + 1 < capacity) {
        out[length] = log_buffer[start + length];
        ++length;
    }
    out[length] = 0;
}

static void draw_processes(void) {
    tui_text(1, 3, "PID  PPID STATE   TICKS HEAP     FD UID NAME", TUI_KEYWORD);
    for (u32 row = 0; row < PROC_VISIBLE; ++row) {
        u32 index = top + row;
        if (index >= (u32)order_count) {
            break;
        }
        int at = order[index];
        const kos_process_info* process = &procs[at];
        int line = 4 + (int)row;
        tui_choice_row(0, line, 80, "", index == selected, 0x1f);
        unsigned char tone = process->pid == (u32)getpid() ? TUI_SUCCESS : TUI_STATUS;
        tui_number(1, line, process->pid, tone);
        tui_number(7, line, process->parent, TUI_STATUS);
        unsigned char state_color = process->state == KOS_PROC_ZOMBIE ? TUI_ERROR
            : process->state == KOS_PROC_WAITING                      ? TUI_WARNING
                                                                      : TUI_STATUS;
        tui_text(13, line, kos_state_name(process->state), state_color);
        tui_number(22, line, process->ticks, TUI_STATUS);
        tui_number(29, line, process->heap_bytes, TUI_STATUS);
        tui_number(40, line, process->open_fds, TUI_STATUS);
        tui_number(44, line, process->uid, TUI_STATUS);
        int name_x = 49 + levels[index] * 2;
        if (name_x > 74) {
            name_x = 74;
        }
        tui_textn(name_x, line, process->name, (u32)(79 - name_x), tone);
    }
    tui_scrollbar(79, 4, PROC_VISIBLE, top, PROC_VISIBLE, (u32)order_count);
    tui_bar(23, "Tab switch | Up/Down select | Enter details | K terminate | R refresh | Q quit");
}

static void draw_log(void) {
    char line[80];
    tui_text(1, 3, "Kernel journal (oldest at top; PageUp/PageDown scroll)", TUI_KEYWORD);
    for (u32 row = 0; row < LOG_VISIBLE; ++row) {
        u32 index = log_top + row;
        if (index >= log_lines) {
            break;
        }
        log_line(index, line, sizeof(line));
        unsigned char tone = TUI_STATUS;
        if (strstr(line, "ERROR")) {
            tone = TUI_ERROR;
        } else if (strstr(line, "WARN")) {
            tone = TUI_WARNING;
        } else if (strstr(line, "DEBUG")) {
            tone = TUI_COMMENT;
        } else if (strstr(line, "INFO")) {
            tone = TUI_SUCCESS;
        }
        tui_textn(1, 4 + (int)row, line, 78, tone);
    }
    tui_text(1, 23, "Lines", TUI_STATUS);
    tui_number(7, 23, log_top + 1, TUI_NUMBER);
    tui_text(12, 23, "of", TUI_STATUS);
    tui_number(15, 23, log_lines, TUI_NUMBER);
    tui_bar(2, "Tab switch | Up/Down | PgUp/PgDn | Home/End | R reload | Q quit");
}

static void draw_system(void) {
    kos_desktop_info info = { 0 };
    ktui_stats memory = { 0 };
    kos_disk_info disk = { 0 };
    kos_pci_device pci[8];
    u32 fb[9] = { 0 };
    char user[32] = "?";
    syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0);
    syscall(9, (u32)&memory, 0, 0, 0);
    syscall(19, (u32)&disk, 0, 0, 0);
    syscall(KOS_SYS_FRAMEBUFFER_INFO, (u32)fb, 0, 0, 0);
    syscall(KOS_SYS_GETUSER, (u32)user, sizeof(user), 0, 0);
    int pci_count = syscall(KOS_SYS_PCI, (u32)pci, 8, 0, 0);
    u32 now = kos_rtc();
    char value[48];

    tui_text(2, 3, "Session", TUI_KEYWORD);
    snprintf(value, sizeof(value), "user=%s uid=%u gid=%u", user, getuid(), getgid());
    tui_text(18, 3, value, TUI_STATUS);

    tui_text(2, 5, "Uptime / tasks", TUI_STATUS);
    snprintf(value, sizeof(value), "%u s / %u", info.uptime, info.processes);
    tui_text(30, 5, value, TUI_NUMBER);

    tui_text(2, 6, "Memory", TUI_STATUS);
    snprintf(
        value,
        sizeof(value),
        "free %u KiB, heap %u/%u bytes, %u pages",
        info.free_kib,
        memory.heap_used,
        memory.heap_committed,
        memory.allocated_pages);
    tui_text(30, 6, value, TUI_NUMBER);

    tui_text(2, 8, "Framebuffer", TUI_STATUS);
    snprintf(
        value,
        sizeof(value),
        "%ux%u graphics=%u mode=%u theme=%u cell=%ux%u",
        info.width,
        info.height,
        info.graphics,
        fb[0],
        fb[1],
        fb[5],
        fb[6]);
    tui_text(30, 8, value, TUI_NUMBER);

    tui_text(2, 10, "Filesystem", TUI_STATUS);
    snprintf(
        value,
        sizeof(value),
        "%s, %u sectors, %u/%u blocks free",
        disk.fs[0] ? disk.fs : "unmounted",
        disk.disk_sectors,
        disk.free_clusters,
        disk.clusters);
    tui_text(30, 10, value, disk.mounted ? TUI_SUCCESS : TUI_ERROR);

    tui_text(2, 12, "Disk model", TUI_STATUS);
    tui_textn(30, 12, disk.model[0] ? disk.model : "unknown", 46, TUI_NUMBER);

    tui_text(2, 14, "PCI devices", TUI_STATUS);
    tui_number(30, 14, pci_count > 0 ? (u32)pci_count : 0, TUI_NUMBER);

    tui_text(2, 16, "CMOS clock", TUI_STATUS);
    snprintf(value, sizeof(value), "%02u:%02u:%02u", (now >> 16) & 255, (now >> 8) & 255, now & 255);
    tui_text(30, 16, value, TUI_NUMBER);

    tui_text(2, 18, "Journal bytes", TUI_STATUS);
    tui_number(30, 18, log_length, TUI_NUMBER);

    tui_bar(23, "Tab switch | R refresh | Q quit");
}

static void show_details(void) {
    if (!order_count) {
        return;
    }
    const kos_process_info* process = &procs[order[selected]];
    if (!tui_modal_begin("Process details", 70, 14)) {
        return;
    }
    tui_text(12, 8, "PID / parent / group", TUI_STATUS);
    tui_number(38, 8, process->pid, TUI_NUMBER);
    tui_number(46, 8, process->parent, TUI_NUMBER);
    tui_number(54, 8, process->group, TUI_NUMBER);
    tui_text(12, 10, "State / scheduled ticks", TUI_STATUS);
    tui_text(38, 10, kos_state_name(process->state), TUI_NUMBER);
    tui_number(46, 10, process->ticks, TUI_NUMBER);
    tui_text(12, 12, "Uid / gid / open descriptors", TUI_STATUS);
    tui_number(38, 12, process->uid, TUI_NUMBER);
    tui_number(46, 12, process->gid, TUI_NUMBER);
    tui_number(54, 12, process->open_fds, TUI_NUMBER);
    tui_text(12, 14, "Committed user heap bytes", TUI_STATUS);
    tui_number(38, 14, process->heap_bytes, TUI_NUMBER);
    tui_text(12, 16, "Program", TUI_STATUS);
    tui_textn(21, 16, process->name, 38, TUI_NUMBER);
    tui_text(12, 18, "Press any key to close", TUI_COMMENT);
    tui_present(79, 24);
    tui_key(1);
    tui_modal_end();
}

static void terminate_selected(void) {
    if (!order_count) {
        return;
    }
    const kos_process_info* process = &procs[order[selected]];
    if (process->pid <= 1 || process->pid == (u32)getpid()) {
        status = "Init and this debugger are protected";
        return;
    }
    if (!tui_confirm("Send SIGTERM to the selected process?")) {
        return;
    }
    int result = kill((int)process->pid);
    status = result ? "Termination failed" : "SIGTERM queued";
    fetch_processes();
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    fetch_processes();
    load_log();
    for (;;) {
        tui_clear(TUI_DESKTOP);
        tui_bar(0, "KDBG - KintsugiOS debug console");
        tui_tabs(1, tab_labels, 3, (unsigned)tab);
        if (tab == 0) {
            draw_processes();
        } else if (tab == 1) {
            draw_log();
        } else {
            draw_system();
        }
        if (tab != 0 && tab != 1) {
            tui_bar(23, status);
        }
        tui_status(24);
        tui_present(79, 24);

        int key = tui_key(2);
        if (key == 'q' || key == 27 || key == TUI_F10) {
            return 0;
        }
        if (key == '\t') {
            tab = (tab + 1) % 3;
            if (tab == 1) {
                load_log();
            }
            continue;
        }
        if (key >= '1' && key <= '3') {
            tab = key - '1';
            if (tab == 1) {
                load_log();
            }
            continue;
        }
        if (key == 'r') {
            fetch_processes();
            load_log();
            status = "Snapshot refreshed";
            continue;
        }
        if (tab == 0) {
            if (key == '\n') {
                show_details();
            } else if (key == 'k') {
                terminate_selected();
            } else {
                tui_list_key(key, &selected, &top, (u32)order_count, PROC_VISIBLE);
            }
        } else if (tab == 1) {
            u32 maximum = log_lines > LOG_VISIBLE ? log_lines - LOG_VISIBLE : 0;
            if (key == TUI_UP || key == TUI_SCROLL_UP) {
                log_top = log_top ? log_top - 1 : 0;
            } else if (key == TUI_DOWN || key == TUI_SCROLL_DOWN) {
                if (log_top < maximum) {
                    ++log_top;
                }
            } else if (key == TUI_PAGE_UP) {
                log_top = log_top > LOG_VISIBLE ? log_top - LOG_VISIBLE : 0;
            } else if (key == TUI_PAGE_DOWN) {
                log_top += LOG_VISIBLE;
                if (log_top > maximum) {
                    log_top = maximum;
                }
            } else if (key == TUI_HOME) {
                log_top = 0;
            } else if (key == TUI_END) {
                log_top = maximum;
            }
        }
    }
}
