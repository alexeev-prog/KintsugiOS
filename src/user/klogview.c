/* KLOGVIEW - scrollable viewer for the in-memory kernel journal.
 *
 * Reads the journal through syscall 17 in 4 KiB chunks, keeps the whole ring
 * buffer (32 KiB), and renders it by line. Search jumps between matching
 * records and tints them, so a boot problem can be found without a serial
 * cable or a second machine.
 */
#include "ktuilib.h"
#include "runtime.h"
#include "sysabi.h"

#define LOG_CAP 32768
#define LINE_MAX 1024
#define VISIBLE 19

static char log_buffer[LOG_CAP];
static u32 log_length, log_lines, log_top;
static u32 line_start[LINE_MAX];
static char query[40];
static const char* status = "Arrows scroll | / search | N next | R reload | S save | Q quit";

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
    for (u32 i = 0; i < log_length && log_lines < LINE_MAX; ++i) {
        if (i == 0 || log_buffer[i - 1] == '\n') {
            line_start[log_lines++] = i;
        }
    }
    u32 maximum = log_lines > VISIBLE ? log_lines - VISIBLE : 0;
    if (log_top > maximum) {
        log_top = maximum;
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

static int line_matches(u32 index) {
    if (!query[0]) {
        return 0;
    }
    char line[LINE_MAX];
    log_line(index, line, sizeof(line));
    return strstr(line, query) != 0;
}

static void jump_to_match(u32 from) {
    if (!query[0]) {
        status = "Search is empty";
        return;
    }
    for (u32 i = from; i < log_lines; ++i) {
        if (line_matches(i)) {
            log_top = i + VISIBLE <= log_lines ? i : (log_lines > VISIBLE ? log_lines - VISIBLE : 0);
            status = "Match found";
            return;
        }
    }
    status = "No match";
}

static int save_log(void) {
    int fd = open("/tmp/klog.txt", KOS_O_WRITE | KOS_O_CREATE | KOS_O_TRUNC);
    if (fd < 0) {
        return 0;
    }
    int ok = write_all(fd, log_buffer, log_length) == (int)log_length;
    close(fd);
    return ok;
}

static void draw(void) {
    char line[LINE_MAX];
    char header[80];
    tui_clear(TUI_DESKTOP);
    tui_bar(0, "KLOGVIEW - kernel journal");
    snprintf(
        header,
        sizeof(header),
        "Lines %u-%u of %u | search: %s",
        log_lines ? log_top + 1 : 0,
        log_top + VISIBLE < log_lines ? log_top + VISIBLE : log_lines,
        log_lines,
        query[0] ? query : "(none)");
    tui_textn(1, 1, header, 78, TUI_KEYWORD);
    for (u32 row = 0; row < VISIBLE; ++row) {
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
        if (query[0] && strstr(line, query)) {
            tone = TUI_VISUAL;
        }
        tui_textn(1, 3 + (int)row, line, 78, tone);
    }
    tui_bar(23, status);
    tui_status(24);
    tui_present(79, 24);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    load_log();
    for (;;) {
        draw();
        int key = tui_key(2);
        if (key == 'q' || key == 27 || key == TUI_F10) {
            return 0;
        }
        u32 maximum = log_lines > VISIBLE ? log_lines - VISIBLE : 0;
        if (key == 'r') {
            load_log();
            status = "Journal reloaded";
        } else if (key == '/') {
            if (tui_prompt("Search kernel journal:", query, sizeof(query))) {
                jump_to_match(log_top);
            }
        } else if (key == 'n') {
            jump_to_match(log_top + VISIBLE);
        } else if (key == 's') {
            status = save_log() ? "Saved /tmp/klog.txt" : "Cannot write /tmp/klog.txt";
        } else if (key == TUI_UP || key == TUI_SCROLL_UP) {
            log_top = log_top ? log_top - 1 : 0;
        } else if (key == TUI_DOWN || key == TUI_SCROLL_DOWN) {
            if (log_top < maximum) {
                ++log_top;
            }
        } else if (key == TUI_PAGE_UP) {
            log_top = log_top > VISIBLE ? log_top - VISIBLE : 0;
        } else if (key == TUI_PAGE_DOWN) {
            log_top += VISIBLE;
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
