/* KintsugiOS installer (TUI).
 *
 * Run as root (`sugo kinstall`). It installs a bootable copy of the running
 * system onto the primary slave ATA disk:
 *
 *   LBA 0        boot sector from /boot/bootsector.bin
 *   LBA 1..      kernel image from /boot/kernel.bin
 *   LBA 2048..   the live root filesystem, sector for sector
 *   MBR          one bootable partition entry describing that filesystem
 *
 * The wizard also prepares the accounts and permissions of the installed
 * system. Because the target is a sector copy of the running root, accounts
 * are created before the copy and travel into the image with /etc/passwd,
 * /etc/shadow and /home.
 */
#include "authabi.h"
#include "desktopabi.h"
#include "errors.h"
#include "ioabi.h"
#include "ktuilib.h"
#include "runtime.h"

#define BOOT_MAX (512u * 1024u)
#define MAX_NEW_USERS 4
#define STEPS 4

enum {
    STEP_DISK,
    STEP_ACCOUNTS,
    STEP_RIGHTS,
    STEP_INSTALL
};

typedef struct {
    char name[32];
    char password[64];
} new_account;

static kos_install_info plan;
static int plan_ready, erase_ok;
static char root_password[64];
static int root_set;
static new_account accounts[MAX_NEW_USERS];
static int account_count;
static int chmod_homes = 1, chmod_shadow = 1;
static int step = STEP_DISK, focus;
static char message[96];
static int message_error;
static int installed;

static const char* const step_titles[STEPS] = { "Target disk", "Accounts", "Permissions", "Install" };

static void note(const char* text) {
    int fd = open("/tmp/kinstall.log", KOS_O_WRITE | KOS_O_CREATE | KOS_O_APPEND);
    if (fd < 0) {
        return;
    }
    write(fd, text, strlen(text));
    write(fd, "\n", 1);
    close(fd);
}

static void set_message(const char* text, int error) {
    tui_copy(message, text, sizeof(message));
    message_error = error;
}

static int fields_for_step(int which) {
    if (which == STEP_DISK) {
        return plan_ready ? 1 : 0;
    }
    if (which == STEP_ACCOUNTS) {
        return 2 + account_count;
    }
    if (which == STEP_RIGHTS) {
        return 2;
    }
    return plan_ready ? 1 : 0;
}

static void describe_size(char* out, u32 capacity, u32 sectors) {
    u32 mib = sectors / 2048u;
    snprintf(out, capacity, "%u MiB (%u sectors)", mib, sectors);
}

/* ---------- account helpers ---------- */

static int secret_prompt(const char* label, char* out, u32 capacity) {
    u32 length = 0;
    out[0] = 0;
    u32 label_length = strlen(label);
    for (;;) {
        tui_fill(1, 23, 78, 1, 0x70);
        tui_text(2, 23, label, 0x70);
        for (u32 i = 0; i < length; ++i) {
            tui_text(2 + (int)label_length + (int)i, 23, "*", 0x70);
        }
        tui_present(2 + (int)label_length + (int)length, 23);
        int key = tui_key(1);
        if (key == 27) {
            return 0;
        }
        if (key == '\n' || key == '\r') {
            return length ? 1 : 0;
        }
        if ((key == 8 || key == TUI_DELETE) && length) {
            out[--length] = 0;
            continue;
        }
        if (key >= 32 && key < 127 && length + 1 < capacity) {
            out[length++] = (char)key;
            out[length] = 0;
        }
    }
}

static int valid_name(const char* name) {
    u32 length = strlen(name);
    if (!length || length > 31 || name[0] == '-') {
        return 0;
    }
    for (u32 i = 0; i < length; ++i) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'
              || c == '-')) {
            return 0;
        }
    }
    return 1;
}

static void add_account(void) {
    if (account_count >= MAX_NEW_USERS) {
        set_message("Account limit reached (4 per install)", 1);
        return;
    }
    char name[32] = "";
    if (!tui_prompt("New account name:", name, sizeof(name))) {
        return;
    }
    if (!valid_name(name)) {
        set_message("Invalid name: use letters, digits, _ or -", 1);
        return;
    }
    for (int i = 0; i < account_count; ++i) {
        if (strcmp(accounts[i].name, name) == 0) {
            set_message("That account is already in the list", 1);
            return;
        }
    }
    char password[64] = "";
    if (!secret_prompt("Password: ", password, sizeof(password))) {
        set_message("A password is required", 1);
        return;
    }
    if (strlen(password) < 3) {
        set_message("Password must be at least 3 characters", 1);
        return;
    }
    tui_copy(accounts[account_count].name, name, sizeof(accounts[0].name));
    tui_copy(accounts[account_count].password, password, sizeof(accounts[0].password));
    ++account_count;
    set_message("Account added; it will exist in the installed system", 0);
}

static void remove_account(void) {
    if (focus < 2 || focus - 2 >= account_count) {
        return;
    }
    int index = focus - 2;
    for (int i = index; i + 1 < account_count; ++i) {
        accounts[i] = accounts[i + 1];
    }
    --account_count;
    if (focus >= fields_for_step(STEP_ACCOUNTS)) {
        --focus;
    }
    set_message("Account removed from the list", 0);
}

/* ---------- installation ---------- */

static int load_file(const char* path, unsigned char* buffer, unsigned capacity, unsigned* length) {
    int fd = open(path, KOS_O_READ);
    if (fd < 0) {
        return -1;
    }
    unsigned total = 0;
    while (total < capacity) {
        unsigned want = capacity - total;
        if (want > 4096) {
            want = 4096;
        }
        int n = read(fd, buffer + total, want);
        if (n <= 0) {
            break;
        }
        total += (unsigned)n;
    }
    close(fd);
    *length = total;
    return total ? 0 : -1;
}

static int apply_accounts(void) {
    if (root_set && syscall(KOS_SYS_USERPASSWD, (u32) "root", 0, (u32)root_password, 0)) {
        return -1;
    }
    for (int i = 0; i < account_count; ++i) {
        int result = syscall(KOS_SYS_USERADD, (u32)accounts[i].name, (u32)accounts[i].password, 0, 0);
        if (result) {
            return -1;
        }
    }
    return 0;
}

static int apply_permissions(void) {
    if (chmod_shadow && syscall(KOS_SYS_CHMOD, (u32) "/etc/shadow", 0600, 0, 0)) {
        return -1;
    }
    if (chmod_homes) {
        for (int i = 0; i < account_count; ++i) {
            char home[64];
            snprintf(home, sizeof(home), "/home/%s", accounts[i].name);
            if (syscall(KOS_SYS_CHMOD, (u32)home, 0700, 0, 0)) {
                return -1;
            }
        }
    }
    return 0;
}

/* The installed system must boot into the account chosen in the wizard, not
 * silently keep the live image's previous default. */
static int apply_default_login(void) {
    const char* name = account_count ? accounts[0].name : root_set ? "root" : 0;
    if (!name) {
        return 0;
    }
    return syscall(10, (u32) "/etc/lastuser", (u32)name, strlen(name), 0) ? -1 : 0;
}

static void draw_progress(u32 done, u32 total, const char* label) {
    tui_fill(2, 12, 76, 5, 0x07);
    tui_text(3, 12, label, 0x0f);
    tui_gauge(3, 14, 60, done, total);
    char percent[16];
    snprintf(percent, sizeof(percent), "%u%%", total ? done * 100u / total : 0);
    tui_text(66, 14, percent, 0x0f);
    tui_present(0, 24);
}

static int install_boot_files(void) {
    static unsigned char boot[BOOT_MAX];
    unsigned sector_length = 0, kernel_length = 0;
    note("boot-read-sector");
    if (load_file("/boot/bootsector.bin", boot, 512, &sector_length) || sector_length != 512) {
        set_message("/boot/bootsector.bin is missing or invalid", 1);
        return -1;
    }
    note("boot-read-kernel");
    if (load_file("/boot/kernel.bin", boot + 512, BOOT_MAX - 512, &kernel_length) || !kernel_length) {
        set_message("/boot/kernel.bin is missing", 1);
        return -1;
    }
    unsigned total = 512 + kernel_length;
    unsigned padded = (total + 511u) & ~511u;
    for (unsigned i = total; i < padded; ++i) {
        boot[i] = 0;
    }
    note("boot-syscall");
    draw_progress(0, 1, "Writing the boot loader and kernel...");
    if (syscall(KOS_SYS_INSTALL, 1, (u32)boot, padded, 0)) {
        set_message("Writing the boot area failed", 1);
        return -1;
    }
    return 0;
}

static int copy_filesystem(void) {
    u32 total = (plan.source_count + KOS_INSTALL_CHUNK_SECTORS - 1) / KOS_INSTALL_CHUNK_SECTORS;
    u32 done = 0;
    while (done < plan.source_count) {
        u32 count = plan.source_count - done;
        if (count > KOS_INSTALL_CHUNK_SECTORS) {
            count = KOS_INSTALL_CHUNK_SECTORS;
        }
        int result = syscall(KOS_SYS_INSTALL, 3, done, count, 0);
        if (result) {
            set_message("Copy failed: check the target disk", 1);
            return -1;
        }
        done += count;
        if (done < 256) {
            note("chunk-ok");
        }
        draw_progress(
            done / KOS_INSTALL_CHUNK_SECTORS, total, "Copying the system files and verifying every chunk...");
    }
    return 0;
}

static int run_install(void) {
    if (!plan_ready || !erase_ok) {
        set_message("Confirm the target disk first", 1);
        return -1;
    }
    note("run-install");
    set_message("Preparing accounts...", 0);
    draw_progress(0, 3, "Preparing accounts and permissions...");
    if (apply_accounts()) {
        set_message("Cannot apply the account settings", 1);
        return -1;
    }
    if (apply_permissions()) {
        set_message("Cannot apply the file permissions", 1);
        return -1;
    }
    if (apply_default_login()) {
        set_message("Cannot set the default login account", 1);
        return -1;
    }
    note("accounts-ok");
    if (install_boot_files()) {
        return -1;
    }
    note("boot-ok");
    if (copy_filesystem()) {
        return -1;
    }
    note("copy-ok");
    draw_progress(2, 3, "Checking the installed filesystem...");
    if (syscall(KOS_SYS_INSTALL, 4, 0, 0, 0)) {
        set_message("The installed filesystem failed its header check", 1);
        return -1;
    }
    draw_progress(3, 3, "Writing the partition table...");
    if (syscall(KOS_SYS_INSTALL, 2, 0, 0, 0)) {
        set_message("Cannot write the partition table", 1);
        return -1;
    }
    installed = 1;
    return 0;
}

/* ---------- drawing ---------- */

static void draw_disk(void) {
    if (!plan_ready) {
        tui_text(3, 4, "No target disk detected.", 0x0c);
        tui_text(3, 6, "Attach a second ATA disk as the primary slave", 0x07);
        tui_text(3, 7, "(QEMU: -device ide-hd,drive=target,bus=ide.0,unit=1)", 0x08);
        return;
    }
    char size[48], partition[48];
    describe_size(size, sizeof(size), plan.target_sectors);
    describe_size(partition, sizeof(partition), plan.source_count);
    tui_text(3, 4, "Target device: IDE primary slave", 0x0f);
    tui_text(5, 5, "Size:", 0x08);
    tui_text(12, 5, size, 0x0f);
    tui_text(5, 6, "Partition:", 0x08);
    char where[48];
    snprintf(where, sizeof(where), "1 at LBA %u, %s", plan.partition_start, partition);
    tui_text(18, 6, where, 0x0f);
    tui_text(5, 7, "Boot loader:", 0x08);
    tui_text(18, 7, "LBA 0, kernel at LBA 1", 0x0f);
    tui_text(3, 9, "The target will be overwritten completely:", 0x0e);
    tui_text(3, 10, "existing partitions, files and boot loaders are lost.", 0x0e);
    tui_text(3, 12, focus == 0 ? ">" : " ", 0x0f);
    tui_text(5, 12, erase_ok ? "[x]" : "[ ]", erase_ok ? 0x0a : 0x0f);
    tui_text(9, 12, "I understand and want to erase this disk", 0x0f);
}

static void draw_accounts(void) {
    tui_text(3, 4, "Administrator (root)", 0x0f);
    tui_text(5, 5, focus == 0 ? ">" : " ", 0x0f);
    tui_text(7, 5, "Password:", 0x08);
    if (root_set) {
        char stars[24];
        u32 length = strlen(root_password);
        if (length > sizeof(stars) - 1) {
            length = sizeof(stars) - 1;
        }
        for (u32 i = 0; i < length; ++i) {
            stars[i] = '*';
        }
        stars[length] = 0;
        tui_text(17, 5, stars, 0x0a);
        tui_text(40, 5, "(will replace the current root password)", 0x08);
    } else {
        tui_text(17, 5, "not set - press Enter", 0x0e);
    }
    tui_text(3, 7, "User accounts in the installed system", 0x0f);
    tui_text(5, 8, focus == 1 ? ">" : " ", 0x0f);
    tui_text(7, 8, "Add an account...", 0x0f);
    for (int i = 0; i < account_count; ++i) {
        int row = 9 + i;
        tui_text(5, row, focus == 2 + i ? ">" : " ", 0x0f);
        tui_text(7, row, accounts[i].name, 0x0f);
        char home[48];
        snprintf(home, sizeof(home), "/home/%s", accounts[i].name);
        tui_text(24, row, home, 0x08);
        tui_text(46, row, "password set", 0x0a);
    }
    if (!account_count) {
        tui_text(7, 9, "No extra accounts yet", 0x08);
    }
    tui_text(3, 15, "Accounts are created before the copy, so they become part", 0x08);
    tui_text(3, 16, "of the installed system together with their home directories.", 0x08);
}

static void draw_rights(void) {
    tui_text(3, 4, "Permissions applied to the installed system", 0x0f);
    tui_text(5, 6, focus == 0 ? ">" : " ", 0x0f);
    tui_text(7, 6, chmod_homes ? "[x]" : "[ ]", chmod_homes ? 0x0a : 0x0f);
    tui_text(11, 6, "Home directories readable only by their owner (0700)", 0x0f);
    tui_text(5, 8, focus == 1 ? ">" : " ", 0x0f);
    tui_text(7, 8, chmod_shadow ? "[x]" : "[ ]", chmod_shadow ? 0x0a : 0x0f);
    tui_text(11, 8, "Password database readable only by root (0600)", 0x0f);
    tui_text(3, 12, "Administration uses the root password: `sugo` elevates a", 0x08);
    tui_text(3, 13, "command after asking for it. New accounts are regular users.", 0x08);
}

static void draw_install(void) {
    if (installed) {
        tui_text(3, 5, "Installation complete.", 0x0a);
        tui_text(3, 7, "Remove the floppy and reboot; the target disk starts", 0x07);
        tui_text(3, 8, "KintsugiOS on its own.", 0x07);
        if (root_set) {
            tui_text(3, 10, "Root password: the one you entered.", 0x08);
        }
        for (int i = 0; i < account_count; ++i) {
            tui_text(3, 11 + i, "Account:", 0x08);
            tui_text(12, 11 + i, accounts[i].name, 0x0f);
        }
        tui_text(3, 16, "Press Esc to leave the installer.", 0x08);
        return;
    }
    tui_text(3, 4, "Ready to install", 0x0f);
    char size[48];
    describe_size(size, sizeof(size), plan.target_sectors);
    tui_text(5, 6, "Target:", 0x08);
    tui_text(13, 6, size, 0x0f);
    tui_text(5, 7, "Partition at LBA:", 0x08);
    tui_number(24, 7, plan.partition_start, 0x0f);
    tui_text(5, 8, "Copied sectors:", 0x08);
    tui_number(21, 8, plan.source_count, 0x0f);
    tui_text(5, 9, "Root password:", 0x08);
    tui_text(20, 9, root_set ? "set" : "unchanged", root_set ? 0x0a : 0x0e);
    tui_text(5, 10, "New accounts:", 0x08);
    tui_number(19, 10, (u32)account_count, 0x0f);
    tui_text(5, 12, focus == 0 ? ">" : " ", 0x0f);
    tui_text(7, 12, "[ Start installation ]", 0x1f);
    tui_text(3, 15, "The copy is verified chunk by chunk while it is written.", 0x08);
}

static void draw(void) {
    tui_clear(0x07);
    tui_bar(0, "KintsugiOS installer");
    for (int i = 0; i < STEPS; ++i) {
        char label[24];
        snprintf(label, sizeof(label), "%d %s", i + 1, step_titles[i]);
        tui_text(2 + i * 18, 1, label, i == step ? 0x1f : 0x08);
    }
    tui_box(1, 2, 78, 19, step_titles[step], 0x07);
    if (step == STEP_DISK) {
        draw_disk();
    } else if (step == STEP_ACCOUNTS) {
        draw_accounts();
    } else if (step == STEP_RIGHTS) {
        draw_rights();
    } else {
        draw_install();
    }
    tui_fill(0, 22, 80, 1, 0x07);
    if (*message) {
        tui_text(2, 22, message, message_error ? 0x0c : 0x0a);
    }
    tui_bar(24, "Up/Down field  Left/Right step  Enter change  Esc quit");
    tui_present(0, 24);
}

/* ---------- main ---------- */

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    int uid = (int)syscall(KOS_SYS_GETUID, 0, 0, 0, 0);
    if (uid != 0) {
        tui_clear(0x07);
        tui_bar(0, "KintsugiOS installer");
        tui_text(3, 4, "Administrator rights are required.", 0x0c);
        tui_text(3, 6, "Run the installer through sugo:", 0x07);
        tui_text(5, 7, "sugo kinstall", 0x0f);
        tui_text(3, 10, "Press any key to leave.", 0x08);
        tui_present(0, 24);
        tui_key(1);
        return 1;
    }
    int result = syscall(KOS_SYS_INSTALL, 0, (u32)&plan, 0, 0);
    if (result == 0) {
        plan_ready = plan.present ? 1 : 0;
    } else {
        plan_ready = 0;
        tui_clear(0x07);
        tui_bar(0, "KintsugiOS installer");
        tui_text(3, 4, "Cannot read the installation plan:", 0x0c);
        tui_text(3, 5, kos_error_text(result), 0x0c);
        if (result == KOS_EPERM) {
            tui_text(3, 7, "Run the installer through sugo: sugo kinstall", 0x0e);
        }
        tui_text(3, 10, "Press any key to leave.", 0x08);
        tui_present(0, 24);
        tui_key(1);
        return 1;
    }
    for (;;) {
        int fields = fields_for_step(step);
        if (focus >= fields) {
            focus = fields ? fields - 1 : 0;
        }
        draw();
        int key = tui_key(1);
        if (key == 27) {
            if (installed || tui_confirm("Leave the installer? y/N")) {
                break;
            }
            continue;
        }
        if (key == '\t' || key == TUI_RIGHT) {
            step = (step + 1) % STEPS;
            focus = 0;
            continue;
        }
        if (key == TUI_LEFT) {
            step = (step + STEPS - 1) % STEPS;
            focus = 0;
            continue;
        }
        if (key == TUI_UP) {
            focus = focus ? focus - 1 : (fields ? fields - 1 : 0);
            continue;
        }
        if (key == TUI_DOWN) {
            focus = fields ? (focus + 1) % fields : 0;
            continue;
        }
        if (key == ' ' && step == STEP_DISK && plan_ready) {
            erase_ok ^= 1;
            continue;
        }
        if (key == ' ' && step == STEP_RIGHTS) {
            if (focus == 0) {
                chmod_homes ^= 1;
            } else {
                chmod_shadow ^= 1;
            }
            continue;
        }
        if (key == TUI_DELETE && step == STEP_ACCOUNTS) {
            remove_account();
            continue;
        }
        if (key != '\n' && key != '\r') {
            continue;
        }
        if (step == STEP_DISK) {
            if (plan_ready) {
                erase_ok ^= 1;
            }
            continue;
        }
        if (step == STEP_ACCOUNTS) {
            if (focus == 0) {
                char password[64] = "";
                if (secret_prompt("New root password: ", password, sizeof(password))) {
                    if (strlen(password) < 3) {
                        set_message("Password must be at least 3 characters", 1);
                    } else {
                        tui_copy(root_password, password, sizeof(root_password));
                        root_set = 1;
                        set_message("Root password will be updated", 0);
                    }
                }
            } else if (focus == 1) {
                add_account();
            }
            continue;
        }
        if (step == STEP_RIGHTS) {
            if (focus == 0) {
                chmod_homes ^= 1;
            } else {
                chmod_shadow ^= 1;
            }
            continue;
        }
        if (step == STEP_INSTALL && !installed) {
            if (!plan_ready) {
                set_message("No target disk available", 1);
                continue;
            }
            if (!erase_ok) {
                set_message("Confirm the erase on the disk step first", 1);
                continue;
            }
            if (run_install()) {
                continue;
            }
            set_message("Installation complete", 0);
        }
    }
    return 0;
}
