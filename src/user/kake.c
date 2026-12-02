/* Kake - make-compatible build tool for KintsugiOS.
 *
 * It understands the part of Makefile syntax used by small Kintsugi
 * projects: variables, .PHONY, explicit rules, prerequisites, automatic
 * variables and tab-indented recipes. Recipes are executed by SHELL.ELF so
 * shell builtins and PATH lookup behave exactly as in an interactive shell.
 */
#include "runtime.h"

#define KAKE_MAX_VARS 32
#define KAKE_MAX_RULES 64
#define KAKE_MAX_DEPS 16
#define KAKE_MAX_RECIPES 16
#define KAKE_MAX_LINE 256
#define KAKE_MAX_TEXT 32768
#define KAKE_MAX_INCLUDE 8

static char source_text[KAKE_MAX_INCLUDE + 1][KAKE_MAX_TEXT];

typedef struct {
    char name[32];
    char value[256];
} kake_variable;

typedef struct {
    char target[64];
    char deps[KAKE_MAX_DEPS][64];
    int dep_count;
    char recipes[KAKE_MAX_RECIPES][KAKE_MAX_LINE];
    int recipe_count;
    int phony;
    int building;
    int done;
} kake_rule;

typedef struct {
    kake_variable vars[KAKE_MAX_VARS];
    int var_count;
    kake_rule rules[KAKE_MAX_RULES];
    int rule_count;
    char default_goal[64];
} kake_file;

static void kprint(const char* text) {
    unsigned n = 0;
    while (text && text[n]) {
        ++n;
    }
    write(1, text, n);
}

static int string_equal(const char* a, const char* b) {
    return strcmp(a, b) == 0;
}

static void string_copy(char* out, const char* in, int capacity) {
    int i = 0;
    while (in && in[i] && i + 1 < capacity) {
        out[i] = in[i];
        ++i;
    }
    out[i] = 0;
}

static unsigned string_length(const char* text) {
    unsigned n = 0;
    while (text && text[n]) {
        ++n;
    }
    return n;
}

static int starts_with(const char* text, const char* prefix) {
    while (*prefix) {
        if (*text++ != *prefix++) {
            return 0;
        }
    }
    return 1;
}

static void resolve_include(const char* base, const char* name, char* out, int capacity) {
    if (name[0] == '/') {
        string_copy(out, name, capacity);
        return;
    }
    int slash = -1;
    for (int i = 0; base[i]; ++i) {
        if (base[i] == '/') {
            slash = i;
        }
    }
    int used = 0;
    for (int i = 0; i <= slash && used + 1 < capacity; ++i) {
        out[used++] = base[i];
    }
    string_copy(out + used, name, capacity - used);
}

static char* trim(char* text) {
    while (*text == ' ' || *text == '\t') {
        ++text;
    }
    int n = (int)string_length(text);
    while (n > 0 && (text[n - 1] == ' ' || text[n - 1] == '\t' || text[n - 1] == '\r')) {
        text[--n] = 0;
    }
    return text;
}

static kake_variable* variable_find(kake_file* file, const char* name) {
    for (int i = 0; i < file->var_count; ++i) {
        if (string_equal(file->vars[i].name, name)) {
            return &file->vars[i];
        }
    }
    return 0;
}

static void variable_set(kake_file* file, const char* name, const char* value, int append, int conditional) {
    kake_variable* variable = variable_find(file, name);
    if (conditional && variable) {
        return;
    }
    if (!variable) {
        if (file->var_count >= KAKE_MAX_VARS) {
            return;
        }
        variable = &file->vars[file->var_count++];
        string_copy(variable->name, name, sizeof(variable->name));
        variable->value[0] = 0;
    }
    if (append && variable->value[0]) {
        unsigned used = string_length(variable->value);
        if (used + 1 < sizeof(variable->value)) {
            variable->value[used++] = ' ';
            string_copy(variable->value + used, value, sizeof(variable->value) - (int)used);
        }
    } else {
        string_copy(variable->value, value, sizeof(variable->value));
    }
}

static kake_rule* rule_find(kake_file* file, const char* target) {
    for (int i = 0; i < file->rule_count; ++i) {
        if (string_equal(file->rules[i].target, target)) {
            return &file->rules[i];
        }
    }
    return 0;
}

static kake_rule* rule_create(kake_file* file, const char* target) {
    kake_rule* rule = rule_find(file, target);
    if (rule || file->rule_count >= KAKE_MAX_RULES) {
        return rule;
    }
    rule = &file->rules[file->rule_count++];
    memset(rule, 0, sizeof(*rule));
    string_copy(rule->target, target, sizeof(rule->target));
    if (!file->default_goal[0] && target[0] != '.') {
        string_copy(file->default_goal, target, sizeof(file->default_goal));
    }
    return rule;
}

static void expand(
    kake_file* file,
    const char* text,
    char* out,
    int capacity,
    const char* at,
    const char* less,
    const char* all,
    const char* stem) {
    int used = 0;
    for (int i = 0; text[i] && used + 1 < capacity;) {
        if (text[i] == '$' && (text[i + 1] == '(' || text[i + 1] == '{')) {
            char close = text[i + 1] == '(' ? ')' : '}';
            char name[64];
            int n = 0;
            i += 2;
            while (text[i] && text[i] != close && n + 1 < (int)sizeof(name)) {
                name[n++] = text[i++];
            }
            name[n] = 0;
            if (text[i] == close) {
                ++i;
            }
            kake_variable* variable = variable_find(file, name);
            const char* value = variable ? variable->value : "";
            while (*value && used + 1 < capacity) {
                out[used++] = *value++;
            }
            continue;
        }
        if (text[i] == '$' && text[i + 1]) {
            const char* value = 0;
            switch (text[i + 1]) {
                case '@':
                    value = at;
                    break;
                case '<':
                    value = less;
                    break;
                case '^':
                    value = all;
                    break;
                case '*':
                    value = stem;
                    break;
                default:
                    break;
            }
            i += 2;
            while (value && *value && used + 1 < capacity) {
                out[used++] = *value++;
            }
            continue;
        }
        out[used++] = text[i++];
    }
    out[used] = 0;
}

static int file_time(const char* path) {
    int fd = open(path, KOS_O_READ);
    if (fd < 0) {
        return 0;
    }
    kos_stat info;
    int result = fstat(fd, &info) ? 0 : (int)info.mtime;
    close(fd);
    return result;
}

static int run_recipe(kake_file* file, kake_rule* rule, int index, int dry) {
    const char* deps = "";
    const char* first = rule->dep_count ? rule->deps[0] : "";
    char all_deps[512];
    all_deps[0] = 0;
    int used = 0;
    for (int i = 0; i < rule->dep_count; ++i) {
        if (i && used + 1 < (int)sizeof(all_deps)) {
            all_deps[used++] = ' ';
        }
        const char* dep = rule->deps[i];
        while (*dep && used + 1 < (int)sizeof(all_deps)) {
            all_deps[used++] = *dep++;
        }
    }
    all_deps[used] = 0;
    deps = all_deps;
    char command[KAKE_MAX_LINE];
    expand(file, rule->recipes[index], command, sizeof(command), rule->target, first, deps, "");
    if (!command[0]) {
        return 0;
    }
    kprint(command);
    kprint("\n");
    if (dry) {
        return 0;
    }
    int fd = open("/tmp/KAKE.SH", KOS_O_WRITE | KOS_O_CREATE | KOS_O_TRUNC);
    if (fd < 0) {
        kprint("kake: cannot create /tmp/KAKE.SH\n");
        return 1;
    }
    const char* header = "#!/bin/SHELL.ELF\n";
    write(fd, header, string_length(header));
    write(fd, command, string_length(command));
    write(fd, "\n", 1);
    close(fd);
    char* args[] = { "shell", "/tmp/KAKE.SH", 0 };
    int pid = spawn("/bin/SHELL.ELF", 2, args);
    if (pid < 0) {
        kprint("kake: cannot start shell\n");
        return 1;
    }
    int status = wait(pid);
    return status == 0 ? 0 : 1;
}

static int build(kake_file* file, const char* goal, int dry, int depth) {
    if (depth > 32) {
        kprint("kake: dependency nesting too deep\n");
        return 1;
    }
    kake_rule* rule = rule_find(file, goal);
    if (!rule) {
        if (file_time(goal)) {
            return 0;
        }
        kprint("kake: no rule to make target '");
        kprint(goal);
        kprint("'\n");
        return 1;
    }
    if (rule->done) {
        return 0;
    }
    if (rule->building) {
        kprint("kake: dependency cycle at '");
        kprint(goal);
        kprint("'\n");
        return 1;
    }
    rule->building = 1;
    int changed = rule->phony || !file_time(goal);
    for (int i = 0; i < rule->dep_count; ++i) {
        if (build(file, rule->deps[i], dry, depth + 1)) {
            rule->building = 0;
            return 1;
        }
        int target_time = file_time(goal);
        int dep_time = file_time(rule->deps[i]);
        if (!target_time || dep_time > target_time) {
            changed = 1;
        }
    }
    if (changed) {
        for (int i = 0; i < rule->recipe_count; ++i) {
            if (run_recipe(file, rule, i, dry)) {
                rule->building = 0;
                return 1;
            }
        }
    }
    rule->building = 0;
    rule->done = 1;
    return 0;
}

static void handle_line(kake_file* file, char* line, kake_rule** active) {
    if (line[0] == '\t') {
        if (*active && (*active)->recipe_count < KAKE_MAX_RECIPES) {
            string_copy((*active)->recipes[(*active)->recipe_count++], line + 1, KAKE_MAX_LINE);
        }
        return;
    }
    char* text = trim(line);
    if (!text[0] || text[0] == '#') {
        return;
    }
    if (starts_with(text, ".PHONY:")) {
        char* names = trim(text + 7);
        char* cursor = names;
        while (*cursor) {
            while (*cursor == ' ' || *cursor == '\t') {
                ++cursor;
            }
            char target[64];
            int n = 0;
            while (*cursor && *cursor != ' ' && *cursor != '\t' && n + 1 < (int)sizeof(target)) {
                target[n++] = *cursor++;
            }
            target[n] = 0;
            if (target[0]) {
                kake_rule* rule = rule_create(file, target);
                if (rule) {
                    rule->phony = 1;
                }
            }
        }
        return;
    }
    char* equals = text;
    while (*equals && *equals != '=') {
        ++equals;
    }
    if (*equals == '=') {
        int append = equals > text && equals[-1] == '+';
        int conditional = equals > text && equals[-1] == '?';
        int colon = equals > text && equals[-1] == ':';
        if (append || conditional || colon) {
            --equals;
        }
        *equals = 0;
        char* name = trim(text);
        char* value = trim(equals + (append ? 2 : 1));
        if (*name) {
            variable_set(file, name, value, append, conditional);
        }
        return;
    }
    char* colon = text;
    while (*colon && *colon != ':') {
        ++colon;
    }
    if (*colon != ':') {
        return;
    }
    *colon = 0;
    char* target = trim(text);
    if (!target[0]) {
        return;
    }
    kake_rule* rule = rule_create(file, target);
    if (!rule) {
        return;
    }
    *active = rule;
    char* deps = trim(colon + 1);
    while (*deps && rule->dep_count < KAKE_MAX_DEPS) {
        while (*deps == ' ' || *deps == '\t') {
            ++deps;
        }
        if (!*deps) {
            break;
        }
        char dep[64];
        int n = 0;
        while (*deps && *deps != ' ' && *deps != '\t' && n + 1 < (int)sizeof(dep)) {
            dep[n++] = *deps++;
        }
        dep[n] = 0;
        string_copy(rule->deps[rule->dep_count++], dep, sizeof(rule->deps[0]));
    }
}

static int parse_file(kake_file* file, const char* path, int depth) {
    if (depth > KAKE_MAX_INCLUDE) {
        return 1;
    }
    int fd = open(path, KOS_O_READ);
    if (fd < 0) {
        return 1;
    }
    char* text = source_text[depth];
    int total = 0, n;
    while (total < KAKE_MAX_TEXT - 1) {
        int want = KAKE_MAX_TEXT - total - 1;
        if (want > 2048) {
            want = 2048;
        }
        n = read(fd, text + total, want);
        if (n <= 0) {
            break;
        }
        total += n;
    }
    close(fd);
    text[total] = 0;
    char line[KAKE_MAX_LINE];
    int used = 0;
    kake_rule* active = 0;
    for (int i = 0; i <= total; ++i) {
        char c = text[i];
        if (c == '\\' && (text[i + 1] == '\n' || text[i + 1] == '\r')) {
            if (text[i + 1] == '\r' && text[i + 2] == '\n') {
                ++i;
            }
            ++i;
            continue;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n' || c == 0) {
            line[used] = 0;
            char* trimmed = trim(line);
            if (starts_with(trimmed, "include ")) {
                char include_name[128];
                char include_path[160];
                expand(file, trim(trimmed + 8), include_name, sizeof(include_name), "", "", "", "");
                resolve_include(path, include_name, include_path, sizeof(include_path));
                if (parse_file(file, include_path, depth + 1)) {
                    kprint("kake: cannot include ");
                    kprint(include_path);
                    kprint("\n");
                }
            } else {
                handle_line(file, line, &active);
            }
            used = 0;
            if (c == 0) {
                break;
            }
            continue;
        }
        if (used + 1 < (int)sizeof(line)) {
            line[used++] = c;
        }
    }
    return 0;
}

int main(int argc, char** argv) {
    const char* path = "KAKEFILE";
    int dry = 0;
    const char* goals[16];
    int goal_count = 0;
    for (int i = 1; i < argc; ++i) {
        if (string_equal(argv[i], "-f") && i + 1 < argc) {
            path = argv[++i];
        } else if (string_equal(argv[i], "-n")) {
            dry = 1;
        } else if (argv[i][0] != '-') {
            if (goal_count < 16) {
                goals[goal_count++] = argv[i];
            }
        }
    }
    static kake_file file;
    memset(&file, 0, sizeof(file));
    if (parse_file(&file, path, 0)) {
        if (string_equal(path, "Kakefile") && !parse_file(&file, "Makefile", 0)) {
            path = "Makefile";
        } else {
            kprint("kake: cannot open ");
            kprint(path);
            kprint("\n");
            return 2;
        }
    }
    if (!goal_count) {
        if (file.default_goal[0]) {
            goals[goal_count++] = file.default_goal;
        } else {
            kprint("kake: no targets\n");
            return 2;
        }
    }
    for (int i = 0; i < goal_count; ++i) {
        if (build(&file, goals[i], dry, 0)) {
            return 1;
        }
    }
    return 0;
}
