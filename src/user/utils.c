#include "authabi.h"
#include "ktuilib.h"
#include "sysabi.h"

static void output(const char* s) {
    write_all(1, s, tui_len(s));
}

static void number(u32 n) {
    char s[11];
    u32 i = 10;
    s[i] = 0;
    do {
        s[--i] = '0' + n % 10;
        n /= 10;
    } while (n);
    output(s + i);
}

static int contains(const char* text, const char* query) {
    for (u32 i = 0;; ++i) {
        u32 j = 0;
        while (query[j] && text[i + j] && query[j] == text[i + j]) {
            ++j;
        }
        if (!query[j]) {
            return 1;
        }
        if (!text[i]) {
            return 0;
        }
    }
}

static int compare(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int walk(const char* path, const char* query, u32 depth) {
    if (depth > 32) {
        output("Traversal depth limit exceeded\n");
        return 1;
    }
    u32 cursor = 0;
    tui_entry entry;
    int result;
    while ((result = syscall(3, (u32)path, (u32)&cursor, (u32)&entry, 0)) > 0) {
        char child[256];
        if (tui_len(path) + tui_len(entry.name) + 2 > sizeof(child)) {
            return 1;
        }
        tui_path(child, path, entry.name);
#if UTIL == 1
        for (u32 i = 0; i < depth; ++i) {
            output("  ");
        }
        output(entry.name);
        output(entry.stat.directory ? "/\n" : "\n");
#else
        if (!query || contains(entry.name, query)) {
            output(child);
            output("\n");
        }
#endif
        if (entry.stat.directory && walk(child, query, depth + 1)) {
            return 1;
        }
    }
    return result < 0;
}

#if UTIL == 11
static void print_process_line(const kos_process_info* process, int depth) {
    for (int i = 0; i < depth; ++i) {
        output("  ");
    }
    output(process->name);
    output(" [");
    output(kos_state_name(process->state));
    output("] pid=");
    number(process->pid);
    output(" ppid=");
    number(process->parent);
    output(" ticks=");
    number(process->ticks);
    output(" heap=");
    number(process->heap_bytes);
    output("\n");
}

static void print_process_children(
    kos_process_info* list, int count, unsigned char* seen, u32 parent, int depth) {
    for (int i = 0; i < count; ++i) {
        if (seen[i] || list[i].parent != parent) {
            continue;
        }
        seen[i] = 1;
        print_process_line(&list[i], depth);
        print_process_children(list, count, seen, list[i].pid, depth + 1);
    }
}
#endif

int main(int argc, char** argv) {
#if UTIL == 1 || UTIL == 2
    const char* path = argc > 1 ? argv[1] : "/";
    output(path);
    output("\n");
    return walk(path, argc > 2 ? argv[2] : 0, 0);
#elif UTIL == 7
    char data[1024];
    u32 offset = 0;
    int n;
    while ((n = syscall(17, offset, (u32)data, sizeof(data), 0)) > 0) {
        syscall(1, (u32)data, n, 0, 0);
        offset += n;
    }
    return n < 0;
#elif UTIL == 8
    int result = syscall(18, 0, 0, 0, 0);
    output(
        result ? "kfsck: FAILED (unmounted, corrupt filesystem or I/O error)\n"
               : "kfsck: ext2 bitmaps/descriptors or KFS2 inodes/extents OK (read only)\n");
    return result ? 1 : 0;
#elif UTIL == 10
    kos_disk_info info = { 0 };
    if (syscall(19, (u32)&info, 0, 0, 0)) {
        output("df: disk information unavailable\n");
        return 1;
    }
    output("Filesystem  Blocks      Used        Free       Use%\n");
    output(info.fs[0] ? info.fs : "unknown");
    output("      ");
    number(info.clusters);
    output("     ");
    number(info.clusters - info.free_clusters);
    output("     ");
    number(info.free_clusters);
    output("     ");
    number(info.clusters ? (info.clusters - info.free_clusters) * 100 / info.clusters : 0);
    output("%\n");
    return 0;
#elif UTIL == 9
    kos_process_info list[16];
    int n = syscall(16, (u32)list, 16, 0, 0);
    output("PID PPID STATE TICKS HEAP_BYTES\n");
    const char* states[] = { "unused", "ready", "running", "waiting", "zombie" };
    for (int i = 0; i < n; ++i) {
        number(list[i].pid);
        output(" ");
        number(list[i].parent);
        output(" ");
        output(list[i].state < 5 ? states[list[i].state] : "?");
        output(" ");
        number(list[i].ticks);
        output(" ");
        number(list[i].heap_bytes);
        output("\n");
    }
    return n < 0;
#elif UTIL == 11
    kos_process_info list[16];
    int count = syscall(16, (u32)list, 16, 0, 0);
    if (count < 0) {
        output("pstree: process information unavailable\n");
        return 1;
    }
    unsigned char visited[16] = { 0 };
    output("pstree: ");
    number((u32)count);
    output(" processes\n");
    print_process_children(list, count, visited, 0, 0);
    /* Orphans whose parent already exited still deserve a root row. */
    for (int i = 0; i < count; ++i) {
        if (!visited[i]) {
            visited[i] = 1;
            print_process_line(&list[i], 0);
            print_process_children(list, count, visited, list[i].pid, 1);
        }
    }
    return 0;
#elif UTIL == 12
    kos_desktop_info desktop = { 0 };
    ktui_stats memory = { 0 };
    kos_disk_info disk = { 0 };
    kos_process_info list[16];
    kos_pci_device pci[8];
    u32 fb[9] = { 0 };
    char user[32] = "unknown";
    char line[160];
    syscall(KOS_SYS_DESKTOP, (u32)&desktop, 0, 0, 0);
    syscall(9, (u32)&memory, 0, 0, 0);
    syscall(19, (u32)&disk, 0, 0, 0);
    syscall(KOS_SYS_FRAMEBUFFER_INFO, (u32)fb, 0, 0, 0);
    syscall(KOS_SYS_GETUSER, (u32)user, sizeof(user), 0, 0);
    int count = syscall(16, (u32)list, 16, 0, 0);
    int pci_count = syscall(KOS_SYS_PCI, (u32)pci, 8, 0, 0);
    u32 uid = syscall(KOS_SYS_GETUID, 0, 0, 0, 0);
    u32 gid = syscall(KOS_SYS_GETGID, 0, 0, 0, 0);
    u32 now = kos_rtc();
    output("KintsugiOS system report\n");
    snprintf(line, sizeof(line), "User: %s (uid=%u gid=%u)\n", user, uid, gid);
    output(line);
    snprintf(
        line,
        sizeof(line),
        "Uptime: %u s, tasks: %d, RAM: %u KiB, free: %u KiB\n",
        desktop.uptime,
        count,
        desktop.ram_kib,
        desktop.free_kib);
    output(line);
    snprintf(
        line,
        sizeof(line),
        "Framebuffer: %ux%u graphics=%u mode=%u theme=%u cell=%ux%u\n",
        desktop.width,
        desktop.height,
        desktop.graphics,
        fb[0],
        fb[1],
        fb[5],
        fb[6]);
    output(line);
    snprintf(
        line,
        sizeof(line),
        "Heap: used=%u free=%u committed=%u pages=%u\n",
        memory.heap_used,
        memory.heap_free,
        memory.heap_committed,
        memory.allocated_pages);
    output(line);
    snprintf(
        line,
        sizeof(line),
        "Disk: %s %s sectors=%u blocks=%u free=%u\n",
        disk.mounted ? "mounted" : "unmounted",
        disk.fs[0] ? disk.fs : "?",
        disk.disk_sectors,
        disk.clusters,
        disk.free_clusters);
    output(line);
    snprintf(line, sizeof(line), "PCI devices: %d\n", pci_count > 0 ? pci_count : 0);
    output(line);
    snprintf(line, sizeof(line), "Clock: %02u:%02u:%02u\n", (now >> 16) & 255, (now >> 8) & 255, now & 255);
    output(line);
    return 0;
#elif UTIL == 13
    kos_desktop_info info = { 0 };
    if (syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0)) {
        output("uptime: system information unavailable\n");
        return 1;
    }
    char line[128];
    snprintf(
        line,
        sizeof(line),
        "up %u s, %u task(s), RAM %u KiB, free %u KiB\n",
        info.uptime,
        info.processes,
        info.ram_kib,
        info.free_kib);
    output(line);
    return 0;
#elif UTIL == 14
    ktui_stats stats = { 0 };
    if (syscall(9, (u32)&stats, 0, 0, 0)) {
        output("free: memory information unavailable\n");
        return 1;
    }
    char line[160];
    snprintf(
        line,
        sizeof(line),
        "RAM %u KiB, pages free %u allocated %u, heap used %u free %u committed %u\n",
        stats.ram_kib,
        stats.free_pages,
        stats.allocated_pages,
        stats.heap_used,
        stats.heap_free,
        stats.heap_committed);
    output(line);
    return 0;
#else
    int index = UTIL == 3 ? 2 : 1;
    if (argc != index && argc != index + 1) {
        output(UTIL == 3 ? "Usage: grep LITERAL [FILE]\n" : "Usage: tail|wc|sort [FILE]\n");
        return 2;
    }
    tui_stat stat = { 0 };
    int fd = argc == index + 1 ? open(argv[index], KOS_O_READ) : 0;
    if (fd < 0) {
        output("Cannot open input\n");
        return 1;
    }
    char* data = malloc(65537);
    if (!data) {
        if (fd) {
            close(fd);
        }
        return 1;
    }
    u32 offset = 0;
    for (;;) {
        u32 size = 65537 - offset;
        if (size > 4096) {
            size = 4096;
        }
        int n = read(fd, data + offset, size);
        if (n < 0) {
            if (fd) {
                close(fd);
            }
            free(data);
            return 1;
        }
        if (!n) {
            break;
        }
        offset += n;
        if (offset > 65536) {
            output("Input exceeds 64 KiB\n");
            if (fd) {
                close(fd);
            }
            free(data);
            return 1;
        }
    }
    if (fd) {
        close(fd);
    }
    stat.size = offset;
    data[stat.size] = 0;
#    if UTIL == 4
    u32 start = stat.size, lines = 0;
    if (start && data[start - 1] == '\n') {
        --start;
    }
    while (start) {
        --start;
        if (data[start] == '\n' && ++lines == 10) {
            ++start;
            break;
        }
    }
    for (u32 i = start; i < stat.size;) {
        u32 n = stat.size - i;
        if (n > 4096) {
            n = 4096;
        }
        write_all(1, data + i, n);
        i += n;
    }
#    elif UTIL == 5
    u32 lines = 0, words = 0;
    int word = 0;
    for (u32 i = 0; i < stat.size; ++i) {
        if (data[i] == '\n') {
            ++lines;
        }
        int in = (unsigned char)data[i] > 32;
        if (in && !word) {
            ++words;
        }
        word = in;
    }
    number(lines);
    output(" ");
    number(words);
    output(" ");
    number(stat.size);
    output("\n");
#    else
    char** lines = malloc(4096 * sizeof(char*));
    if (!lines) {
        free(data);
        return 1;
    }
    u32 count = 0;
    for (u32 i = 0; i < stat.size;) {
        if (count == 4096) {
            output("Too many lines (limit 4096)\n");
            free(lines);
            free(data);
            return 1;
        }
        lines[count++] = data + i;
        while (i < stat.size && data[i] != '\n') {
            ++i;
        }
        if (i < stat.size) {
            data[i++] = 0;
        }
    }
#        if UTIL == 6
    for (u32 i = 1; i < count; ++i) {
        char* value = lines[i];
        u32 j = i;
        while (j && compare(lines[j - 1], value) > 0) {
            lines[j] = lines[j - 1];
            --j;
        }
        lines[j] = value;
    }
#        endif
    int matched = 0;
    for (u32 i = 0; i < count; ++i) {
        if (UTIL != 3 || contains(lines[i], argv[1])) {
            /* Console writes are bounded to 4096 bytes. */
            u32 n = tui_len(lines[i]);
            for (u32 pos = 0; pos < n;) {
                u32 size = n - pos;
                if (size > 4096) {
                    size = 4096;
                }
                write_all(1, lines[i] + pos, size);
                pos += size;
            }
            output("\n");
            matched = 1;
        }
    }
    free(lines);
    if (UTIL == 3 && !matched) {
        free(data);
        return 1;
    }
#    endif
    free(data);
    return 0;
#endif
}
