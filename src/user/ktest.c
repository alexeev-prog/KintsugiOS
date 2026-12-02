/* KTEST - interactive system self-test.
 *
 * Runs a compact suite against the public ring-3 ABI: desktop and framebuffer
 * info, process enumeration, VFS write/read/unlink, directory iteration,
 * disk metadata, heap pattern integrity, the kernel journal, the CMOS clock
 * and the filesystem consistency check. Results stay on screen and can be
 * written to /tmp/ktest.log for inclusion in a bug report.
 */
#include "desktopabi.h"
#include "ioabi.h"
#include "ktuilib.h"
#include "posix.h"
#include "runtime.h"
#include "sysabi.h"

#define TEST_COUNT 10

typedef struct {
    const char* name;
    int pass;
    char detail[64];
} test_case;

static test_case tests[TEST_COUNT];
static const char* status = "R rerun | S save report | Q quit";

static void set_result(int index, int pass, const char* detail) {
    tests[index].pass = pass;
    tui_copy(tests[index].detail, detail, sizeof(tests[index].detail));
}

static void test_desktop(void) {
    kos_desktop_info info = { 0 };
    int ok = syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0) == 0;
    char detail[64];
    snprintf(detail, sizeof(detail), "ram=%u KiB tasks=%u up=%us", info.ram_kib, info.processes, info.uptime);
    set_result(0, ok && info.ram_kib > 0 && info.processes > 0 && info.width >= 320, detail);
}

static void test_framebuffer(void) {
    u32 fb[9] = { 0 };
    int ok = syscall(KOS_SYS_FRAMEBUFFER_INFO, (u32)fb, 0, 0, 0) == 0;
    char detail[64];
    snprintf(detail, sizeof(detail), "mode=%u theme=%u cell=%ux%u", fb[0], fb[1], fb[5], fb[6]);
    set_result(1, ok && fb[0] < KOS_VIDEO_MODES && fb[1] < KOS_FRAMEBUFFER_THEMES && fb[5] && fb[6], detail);
}

static void test_processes(void) {
    kos_process_info list[16];
    int count = syscall(16, (u32)list, 16, 0, 0);
    int self = getpid();
    int ok = count > 0;
    int found = 0;
    for (int i = 0; i < count; ++i) {
        if (list[i].pid == (u32)self && list[i].state <= KOS_PROC_ZOMBIE) {
            found = 1;
        }
        if (list[i].state > KOS_PROC_ZOMBIE || !list[i].name[0]) {
            ok = 0;
        }
    }
    char detail[64];
    snprintf(detail, sizeof(detail), "tasks=%d self=%d valid=%s", count, self, ok ? "yes" : "no");
    set_result(2, ok && found, detail);
}

static void test_vfs(void) {
    char path[64];
    snprintf(path, sizeof(path), "/tmp/ktest-%d.tmp", getpid());
    static const char payload[] = "kintsugi-vfs-selftest";
    char readback[32];
    int ok = 0;
    int fd = open(path, KOS_O_WRITE | KOS_O_CREATE | KOS_O_TRUNC);
    if (fd >= 0) {
        int wrote = write(fd, payload, sizeof(payload) - 1);
        close(fd);
        if (wrote == (int)(sizeof(payload) - 1)) {
            fd = open(path, KOS_O_READ);
            if (fd >= 0) {
                int got = read(fd, readback, sizeof(readback) - 1);
                close(fd);
                if (got == (int)(sizeof(payload) - 1)) {
                    readback[got] = 0;
                    ok = strcmp(readback, payload) == 0;
                }
            }
        }
        if (unlink(path)) {
            ok = 0;
        }
    }
    set_result(3, ok, ok ? "write/read/unlink /tmp" : "temporary file failed");
}

static void test_directories(void) {
    int entries = 0;
    DIR* directory = opendir("/bin");
    if (directory) {
        kos_dirent_t* entry;
        while ((entry = readdir(directory)) != 0 && entries < 999) {
            (void)entry;
            ++entries;
        }
        closedir(directory);
    }
    char detail[64];
    snprintf(detail, sizeof(detail), "entries in /bin: %d", entries);
    set_result(4, entries > 0, detail);
}

static void test_disk(void) {
    kos_disk_info disk = { 0 };
    int result = syscall(19, (u32)&disk, 0, 0, 0);
    char detail[64];
    snprintf(
        detail,
        sizeof(detail),
        "fs=%s sectors=%u free=%u",
        disk.fs[0] ? disk.fs : "?",
        disk.disk_sectors,
        disk.free_clusters);
    set_result(5, result == 0 && disk.mounted && disk.disk_sectors > 0, detail);
}

static void test_heap(void) {
    u32 size = 32768;
    unsigned char* block = malloc(size);
    int ok = block != 0;
    if (block) {
        for (u32 i = 0; i < size; ++i) {
            block[i] = (unsigned char)(i * 7 + 3);
        }
        for (u32 i = 0; i < size; ++i) {
            if (block[i] != (unsigned char)(i * 7 + 3)) {
                ok = 0;
                break;
            }
        }
        free(block);
    }
    set_result(6, ok, ok ? "32 KiB fill/verify/free" : "allocation failed");
}

static void test_journal(void) {
    char log[256];
    int bytes = syscall(17, 0, (u32)log, sizeof(log), 0);
    char detail[64];
    snprintf(detail, sizeof(detail), "journal bytes: %d", bytes);
    set_result(7, bytes > 0, detail);
}

static void test_clock(void) {
    u32 now = kos_rtc();
    u32 hour = (now >> 16) & 255, minute = (now >> 8) & 255, second = now & 255;
    char detail[64];
    snprintf(detail, sizeof(detail), "%02u:%02u:%02u", hour, minute, second);
    set_result(8, hour < 24 && minute < 60 && second < 60, detail);
}

static void test_filesystem(void) {
    int result = syscall(18, 0, 0, 0, 0);
    set_result(
        9, result == 0, result == 0 ? "allocation metadata consistent" : "check failed or not mounted");
}

static void run_tests(void) {
    static const char* const names[TEST_COUNT] = { "Desktop ABI",     "Framebuffer ABI",  "Process ABI",
                                                   "VFS create/read", "Directory stream", "Disk metadata",
                                                   "User heap",       "Kernel journal",   "CMOS clock",
                                                   "Filesystem check" };
    for (int i = 0; i < TEST_COUNT; ++i) {
        tests[i].name = names[i];
        tests[i].pass = 0;
        tests[i].detail[0] = 0;
    }
    test_desktop();
    test_framebuffer();
    test_processes();
    test_vfs();
    test_directories();
    test_disk();
    test_heap();
    test_journal();
    test_clock();
    test_filesystem();
}

static int passed(void) {
    int count = 0;
    for (int i = 0; i < TEST_COUNT; ++i) {
        if (tests[i].pass) {
            ++count;
        }
    }
    return count;
}

static int save_report(void) {
    char report[2048];
    u32 used = 0;
    used += (u32)snprintf(
        report + used,
        sizeof(report) - used,
        "KintsugiOS self-test\nuser=%u passed=%d failed=%d\n",
        getuid(),
        passed(),
        TEST_COUNT - passed());
    for (int i = 0; i < TEST_COUNT; ++i) {
        used += (u32)snprintf(
            report + used,
            sizeof(report) - used,
            "%2d %s %s: %s\n",
            i + 1,
            tests[i].pass ? "PASS" : "FAIL",
            tests[i].name,
            tests[i].detail);
    }
    int fd = open("/tmp/ktest.log", KOS_O_WRITE | KOS_O_CREATE | KOS_O_TRUNC);
    if (fd < 0) {
        return 0;
    }
    int ok = write_all(fd, report, used) == (int)used;
    close(fd);
    return ok;
}

static void draw(void) {
    tui_clear(TUI_DESKTOP);
    tui_bar(0, "KTEST - KintsugiOS system self-test");
    tui_text(2, 2, "#   RESULT  CHECK               DETAIL", TUI_KEYWORD);
    for (int i = 0; i < TEST_COUNT; ++i) {
        int row = 4 + i;
        unsigned char tone = tests[i].pass ? TUI_SUCCESS : TUI_ERROR;
        tui_number(2, row, (u32)i + 1, TUI_NUMBER);
        tui_text(6, row, tests[i].pass ? "PASS" : "FAIL", tone);
        tui_textn(13, row, tests[i].name, 19, TUI_STATUS);
        tui_textn(33, row, tests[i].detail, 45, 0x1f);
    }
    tui_text(2, 15, "Summary", TUI_KEYWORD);
    tui_text(12, 15, "passed", TUI_STATUS);
    tui_number(20, 15, (u32)passed(), TUI_SUCCESS);
    tui_text(23, 15, "failed", TUI_STATUS);
    tui_number(31, 15, (u32)(TEST_COUNT - passed()), passed() == TEST_COUNT ? TUI_SUCCESS : TUI_ERROR);
    tui_text(2, 17, "The suite uses only public syscalls and temporary files;", TUI_COMMENT);
    tui_text(2, 18, "it is safe to run on a live system.", TUI_COMMENT);
    tui_bar(23, status);
    tui_status(24);
    tui_present(79, 24);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    run_tests();
    status = passed() == TEST_COUNT ? "All checks passed | R rerun | S save | Q quit"
                                    : "Some checks failed | R rerun | S save | Q quit";
    for (;;) {
        draw();
        int key = tui_key(1);
        if (key == 'q' || key == 27 || key == TUI_F10) {
            return passed() == TEST_COUNT ? 0 : 1;
        }
        if (key == 'r') {
            run_tests();
            status = passed() == TEST_COUNT ? "All checks passed" : "Some checks failed";
        }
        if (key == 's') {
            status = save_report() ? "Report written to /tmp/ktest.log" : "Cannot write /tmp/ktest.log";
        }
    }
}
