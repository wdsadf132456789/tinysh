#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "line.h"
#include "tinysh.h"

extern char **environ;

int g_last_status = 0;
int g_exit_requested = 0;
int g_interactive = 0;
long g_last_bg_pid = 0;

const char *const g_builtin_names[] = {
    ":",
    ".",
    "[",
    "cd",
    "pwd",
    "exit",
    "export",
    "unset",
    "history",
    "help",
    "wait",
    "true",
    "false",
    "type",
    "alias",
    "unalias",
    "echo",
    "eval",
    "exec",
    "source",
    "command",
    "printf",
    "read",
    "test",
    "set",
    "umask",
    "times",
    "readonly",
    "return",
    "pushd",
    "popd",
    "dirs",
    "ulimit",
    "jobs",
    "undo",
    "redo",
    "snapshots",
    "checkpoint",
    NULL
};

#define MAX_ALIASES 128
#define ALIAS_NAME_MAX 64

typedef struct {
    char name[ALIAS_NAME_MAX];
    char *value;
} Alias;

static Alias g_aliases[MAX_ALIASES];
static int g_naliases = 0;

static int alias_valid_name(const char *s) {
    if (!s || !*s || strlen(s) >= ALIAS_NAME_MAX)
        return 0;
    if (!(*s == '_' || (*s >= 'A' && *s <= 'Z') ||
          (*s >= 'a' && *s <= 'z')))
        return 0;
    for (s++; *s; s++) {
        if (!(*s == '_' || (*s >= 'A' && *s <= 'Z') ||
              (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9')))
            return 0;
    }
    return 1;
}

static int alias_find(const char *name) {
    for (int i = 0; i < g_naliases; i++) {
        if (strcmp(g_aliases[i].name, name) == 0)
            return i;
    }
    return -1;
}

static const char *alias_get(const char *name) {
    int i = alias_find(name);
    return i >= 0 ? g_aliases[i].value : NULL;
}

static int alias_define(const char *name, const char *value) {
    if (!alias_valid_name(name)) {
        fprintf(stderr, "tinysh: alias: %s: invalid name\n", name);
        return 1;
    }
    int i = alias_find(name);
    if (i < 0) {
        if (g_naliases >= MAX_ALIASES) {
            fprintf(stderr, "tinysh: alias: too many aliases\n");
            return 1;
        }
        i = g_naliases++;
        snprintf(g_aliases[i].name, sizeof g_aliases[i].name, "%s", name);
        g_aliases[i].value = NULL;
    }
    char *dup = strdup(value);
    if (!dup)
        return 1;
    free(g_aliases[i].value);
    g_aliases[i].value = dup;
    return 0;
}

static int alias_remove(const char *name) {
    int i = alias_find(name);
    if (i < 0) {
        fprintf(stderr, "tinysh: unalias: %s: not found\n", name);
        return 1;
    }
    free(g_aliases[i].value);
    memmove(&g_aliases[i], &g_aliases[i + 1],
            (size_t)(g_naliases - i - 1) * sizeof g_aliases[0]);
    g_naliases--;
    return 0;
}

static int is_alias_sep(unsigned char c) {
    return c == ';' || c == '|' || c == '&' || c == '\n' ||
           isspace(c) != 0;
}

static int is_alias_cmd_sep(unsigned char c) {
    return c == ';' || c == '|' || c == '&' || c == '\n';
}

/* One expansion pass: replace alias words at command positions. */
static char *alias_pass(const char *line) {
    size_t cap = strlen(line) * 4 + 64;
    char *out = malloc(cap);
    if (!out)
        return NULL;
    size_t len = 0;
    const char *p = line;
    int at_cmd = 1;
    char quote = 0;

    out[0] = '\0';
    while (*p) {
        unsigned char c = (unsigned char)*p;
        if (quote) {
            if (c == '\\' && quote == '"' && p[1]) {
                if (len + 2 >= cap) { free(out); return NULL; }
                out[len++] = *p++;
                out[len++] = *p++;
                continue;
            }
            if (c == quote)
                quote = 0;
            if (len + 1 >= cap) { free(out); return NULL; }
            out[len++] = *p++;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = (char)c;
            if (len + 1 >= cap) { free(out); return NULL; }
            out[len++] = *p++;
            at_cmd = 0;
            continue;
        }
        if (c == '\\' && p[1]) {
            if (len + 2 >= cap) { free(out); return NULL; }
            out[len++] = *p++;
            out[len++] = *p++;
            at_cmd = 0;
            continue;
        }
        if (at_cmd && !is_alias_sep(c)) {
            const char *start = p;
            while (*p && !is_alias_sep((unsigned char)*p))
                p++;
            size_t n = (size_t)(p - start);
            char word[ALIAS_NAME_MAX];
            if (n < sizeof word) {
                memcpy(word, start, n);
                word[n] = '\0';
                const char *val = alias_get(word);
                if (val) {
                    size_t vlen = strlen(val);
                    if (len + vlen >= cap) { free(out); return NULL; }
                    memcpy(out + len, val, vlen);
                    len += vlen;
                    out[len] = '\0';
                    at_cmd = 1;  /* replacement may begin with another alias */
                    continue;
                }
            }
            if (len + n >= cap) { free(out); return NULL; }
            memcpy(out + len, start, n);
            len += n;
            out[len] = '\0';
            at_cmd = 0;
            continue;
        }
        if (len + 1 >= cap) { free(out); return NULL; }
        out[len++] = *p++;
        out[len] = '\0';
        if (is_alias_cmd_sep(c))
            at_cmd = 1;
    }
    out[len] = '\0';
    return out;
}

char *expand_aliases(const char *line) {
    if (g_naliases == 0)
        return strdup(line);
    char *cur = strdup(line);
    if (!cur)
        return NULL;
    for (int pass = 0; pass < 32; pass++) {
        char *next = alias_pass(cur);
        if (!next) { free(cur); return NULL; }
        int same = (strcmp(next, cur) == 0);
        free(cur);
        cur = next;
        if (same)
            break;
    }
    return cur;
}

int is_builtin(const char *name) {
    if (!name)
        return 0;
    for (int i = 0; g_builtin_names[i]; i++) {
        if (strcmp(name, g_builtin_names[i]) == 0)
            return 1;
    }
    return 0;
}

static int valid_name(const char *s) {
    if (!s || !(*s == '_' || (*s >= 'A' && *s <= 'Z') ||
                (*s >= 'a' && *s <= 'z')))
        return 0;
    for (s++; *s; s++) {
        if (!(*s == '_' || (*s >= 'A' && *s <= 'Z') ||
              (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9')))
            return 0;
    }
    return 1;
}

/* Read-only variables are tracked by name so assignments, export, read,
   and unset cannot modify or remove them. */
#define MAX_READONLY 128

static char *g_readonly[MAX_READONLY];
static int g_nreadonly = 0;

static int is_readonly(const char *name) {
    for (int i = 0; i < g_nreadonly; i++) {
        if (strcmp(g_readonly[i], name) == 0)
            return 1;
    }
    return 0;
}

static int mark_readonly(const char *name) {
    if (is_readonly(name))
        return 0;
    if (g_nreadonly >= MAX_READONLY) {
        fprintf(stderr, "tinysh: readonly: too many variables\n");
        return 1;
    }
    char *dup = strdup(name);
    if (!dup)
        return 1;
    g_readonly[g_nreadonly++] = dup;
    return 0;
}

static int set_variable(const char *name, const char *value, const char *cmd) {
    if (is_readonly(name)) {
        fprintf(stderr, "tinysh: %s: %s: readonly variable\n", cmd, name);
        return 1;
    }
    if (setenv(name, value, 1) != 0) {
        fprintf(stderr, "tinysh: %s: %s: %s\n", cmd, name, strerror(errno));
        return 1;
    }
    return 0;
}

static int status_from_wait(int st, int *signaled) {
    if (signaled)
        *signaled = 0;
    if (WIFEXITED(st))
        return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) {
        if (signaled)
            *signaled = 1;
        return 128 + WTERMSIG(st);
    }
    return 1;
}

/* Background jobs are remembered so `wait` can report their real status
   even if they finished before it was called. */
#define MAX_BG_JOBS 64

enum { BG_FREE = 0, BG_RUNNING, BG_DONE };

typedef struct {
    pid_t pid;
    int state;
    int status;
} BgJob;

static BgJob bg_jobs[MAX_BG_JOBS];

static BgJob *bg_find(pid_t pid) {
    for (int i = 0; i < MAX_BG_JOBS; i++) {
        if (bg_jobs[i].state != BG_FREE && bg_jobs[i].pid == pid)
            return &bg_jobs[i];
    }
    return NULL;
}

static void bg_record(pid_t pid) {
    for (int i = 0; i < MAX_BG_JOBS; i++) {
        if (bg_jobs[i].state == BG_FREE) {
            bg_jobs[i].pid = pid;
            bg_jobs[i].state = BG_RUNNING;
            bg_jobs[i].status = 0;
            return;
        }
    }
}

static void bg_mark(pid_t pid, int st) {
    BgJob *j = bg_find(pid);
    if (!j)
        return;
    j->state = BG_DONE;
    j->status = status_from_wait(st, NULL);
}

static int bg_wait_one(BgJob *j) {
    if (j->state == BG_DONE)
        return j->status;

    int st;
    pid_t r;
    do {
        r = waitpid(j->pid, &st, 0);
    } while (r < 0 && errno == EINTR);

    if (r < 0) {
        j->state = BG_DONE;
        j->status = 127;
        return 127;
    }
    j->state = BG_DONE;
    j->status = status_from_wait(st, NULL);
    return j->status;
}

/* Returns 1 and fills name/value for NAME=value, 0 if not an assignment,
   -1 on allocation failure. */
static int assignment_split(const char *s, char **name, const char **value) {
    const char *eq = strchr(s, '=');
    if (!eq || eq == s)
        return 0;
    size_t n = (size_t)(eq - s);
    char *nm = malloc(n + 1);
    if (!nm)
        return -1;
    memcpy(nm, s, n);
    nm[n] = '\0';
    if (!valid_name(nm)) {
        free(nm);
        return 0;
    }
    *name = nm;
    *value = eq + 1;
    return 1;
}

static int all_assignments(const Command *cmd) {
    if (cmd->argc == 0)
        return 0;
    for (int i = 0; i < cmd->argc; i++) {
        char *name = NULL;
        const char *value = NULL;
        int r = assignment_split(cmd->argv[i], &name, &value);
        free(name);
        if (r <= 0)
            return 0;
    }
    return 1;
}

static int apply_assignments(const Command *cmd) {
    int status = 0;
    for (int i = 0; i < cmd->argc; i++) {
        char *name = NULL;
        const char *value = NULL;
        int r = assignment_split(cmd->argv[i], &name, &value);
        if (r <= 0) {
            status = 1;
            continue;
        }
        status |= set_variable(name, value, "setenv");
        free(name);
    }
    return status;
}

static int builtin_wait(const Command *cmd) {
    int status = 0;

    if (cmd->argc == 1) {
        int tracked = 0;
        for (int i = 0; i < MAX_BG_JOBS; i++) {
            BgJob *j = &bg_jobs[i];
            if (j->state == BG_FREE)
                continue;
            tracked = 1;
            status = bg_wait_one(j);
            j->state = BG_FREE;
        }
        if (tracked)
            return status;

        int st;
        pid_t r;
        do {
            r = waitpid(-1, &st, 0);
            if (r > 0)
                status = status_from_wait(st, NULL);
        } while (r > 0 || (r < 0 && errno == EINTR));
        if (r < 0 && errno != ECHILD) {
            fprintf(stderr, "tinysh: wait: %s\n", strerror(errno));
            return 1;
        }
        return status;
    }

    for (int i = 1; i < cmd->argc; i++) {
        char *end = NULL;
        errno = 0;
        long v = strtol(cmd->argv[i], &end, 10);
        if (errno != 0 || end == cmd->argv[i] || *end != '\0' || v < 0) {
            fprintf(stderr, "tinysh: wait: %s: not a pid\n", cmd->argv[i]);
            status = 127;
            continue;
        }

        BgJob *j = bg_find((pid_t)v);
        if (j) {
            status = bg_wait_one(j);
            j->state = BG_FREE;
            continue;
        }

        int st;
        pid_t r;
        do {
            r = waitpid((pid_t)v, &st, 0);
        } while (r < 0 && errno == EINTR);
        if (r < 0) {
            fprintf(stderr, "tinysh: wait: %s: %s\n", cmd->argv[i],
                    strerror(errno));
            status = 127;
        } else {
            status = status_from_wait(st, NULL);
        }
    }
    return status;
}

#define MAX_DIR_STACK 64

static char *dir_stack[MAX_DIR_STACK];
static int dir_stack_len = 0;

static void dir_stack_clear(void) {
    for (int i = 0; i < dir_stack_len; i++)
        free(dir_stack[i]);
    dir_stack_len = 0;
}

static int dir_stack_push(const char *path) {
    if (dir_stack_len >= MAX_DIR_STACK) {
        fprintf(stderr, "tinysh: directory stack full\n");
        return 1;
    }
    char *dup = strdup(path);
    if (!dup)
        return 1;
    dir_stack[dir_stack_len++] = dup;
    return 0;
}

static int cd_to(const char *target, int print_target, int physical) {
    char oldcwd[PATH_MAX];
    int have_old = getcwd(oldcwd, sizeof oldcwd) != NULL;

    char *resolved = NULL;
    if (physical) {
        resolved = realpath(target, NULL);
        if (!resolved) {
            fprintf(stderr, "tinysh: cd: %s: %s\n", target, strerror(errno));
            return 1;
        }
        target = resolved;
    }

    if (chdir(target) != 0) {
        fprintf(stderr, "tinysh: cd: %s: %s\n", target, strerror(errno));
        free(resolved);
        return 1;
    }
    if (print_target)
        printf("%s\n", target);

    char newcwd[PATH_MAX];
    if (getcwd(newcwd, sizeof newcwd) != NULL) {
        if (have_old)
            setenv("OLDPWD", oldcwd, 1);
        setenv("PWD", newcwd, 1);
    }
    free(resolved);
    return 0;
}

static int builtin_cd(const Command *cmd) {
    int physical = 0;
    int i = 1;
    while (i < cmd->argc && cmd->argv[i][0] == '-' && cmd->argv[i][1] != '\0') {
        const char *opt = cmd->argv[i];
        if (strcmp(opt, "-P") == 0) physical = 1;
        else if (strcmp(opt, "-L") == 0) physical = 0;
        else if (strcmp(opt, "--") == 0) { i++; break; }
        else {
            fprintf(stderr, "tinysh: cd: %s: invalid option\n", opt);
            return 2;
        }
        i++;
    }
    if (cmd->argc - i > 1) {
        fprintf(stderr, "tinysh: cd: too many arguments\n");
        return 1;
    }

    const char *target;
    int print_target = 0;
    if (i == cmd->argc) {
        target = getenv("HOME");
        if (!target) {
            fprintf(stderr, "tinysh: cd: HOME not set\n");
            return 1;
        }
    } else if (strcmp(cmd->argv[i], "-") == 0) {
        target = getenv("OLDPWD");
        if (!target) {
            fprintf(stderr, "tinysh: cd: OLDPWD not set\n");
            return 1;
        }
        print_target = 1;
    } else {
        target = cmd->argv[i];
    }
    return cd_to(target, print_target, physical);
}

static int builtin_pwd(const Command *cmd) {
    int physical = 1;
    for (int i = 1; i < cmd->argc; i++) {
        if (strcmp(cmd->argv[i], "-P") == 0) physical = 1;
        else if (strcmp(cmd->argv[i], "-L") == 0) physical = 0;
        else {
            fprintf(stderr, "tinysh: pwd: %s: invalid option\n", cmd->argv[i]);
            return 2;
        }
    }
    if (!physical) {
        const char *env_pwd = getenv("PWD");
        struct stat a, b;
        if (env_pwd && *env_pwd == '/' &&
            stat(env_pwd, &a) == 0 && stat(".", &b) == 0 &&
            a.st_dev == b.st_dev && a.st_ino == b.st_ino) {
            puts(env_pwd);
            return 0;
        }
    }
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof cwd)) {
        fprintf(stderr, "tinysh: pwd: %s\n", strerror(errno));
        return 1;
    }
    puts(cwd);
    return 0;
}

static int builtin_exit(const Command *cmd) {
    if (cmd->argc > 2) {
        fprintf(stderr, "tinysh: exit: too many arguments\n");
        return 1;
    }
    int code;
    if (cmd->argc == 2) {
        char *end = NULL;
        errno = 0;
        long v = strtol(cmd->argv[1], &end, 10);
        if (errno != 0 || end == cmd->argv[1] || *end != '\0') {
            fprintf(stderr, "tinysh: exit: %s: numeric argument required\n",
                    cmd->argv[1]);
            code = 2;
        } else {
            code = (int)(v & 255);
        }
    } else {
        code = g_last_status;
    }
    g_exit_requested = 1;
    return code;
}

static int builtin_export(const Command *cmd) {
    if (cmd->argc == 1) {
        for (char **e = environ; *e; e++)
            printf("declare -x %s\n", *e);
        return 0;
    }

    int status = 0;
    for (int i = 1; i < cmd->argc; i++) {
        const char *arg = cmd->argv[i];
        const char *eq = strchr(arg, '=');
        if (eq) {
            size_t n = (size_t)(eq - arg);
            char *name = strndup(arg, n);
            if (!name) {
                status = 1;
                continue;
            }
            if (!valid_name(name)) {
                fprintf(stderr, "tinysh: export: %s: not a valid identifier\n",
                        name);
                free(name);
                status = 1;
                continue;
            }
            status |= set_variable(name, eq + 1, "export");
            free(name);
        } else if (valid_name(arg)) {
            const char *v = getenv(arg);
            if (v)
                status |= set_variable(arg, v, "export");
        } else {
            fprintf(stderr, "tinysh: export: %s: not a valid identifier\n",
                    arg);
            status = 1;
        }
    }
    return status;
}

static int builtin_unset(const Command *cmd) {
    int status = 0;
    for (int i = 1; i < cmd->argc; i++) {
        if (!valid_name(cmd->argv[i])) {
            fprintf(stderr, "tinysh: unset: %s: not a valid identifier\n",
                    cmd->argv[i]);
            status = 1;
            continue;
        }
        if (is_readonly(cmd->argv[i])) {
            fprintf(stderr, "tinysh: unset: %s: readonly variable\n",
                    cmd->argv[i]);
            status = 1;
            continue;
        }
        if (unsetenv(cmd->argv[i]) != 0) {
            fprintf(stderr, "tinysh: unset: %s: %s\n", cmd->argv[i],
                    strerror(errno));
            status = 1;
        }
    }
    return status;
}

static char *default_history_path(void) {
    const char *p = getenv("TINYSH_HISTORY");
    if (p && *p)
        return strdup(p);
    const char *home = getenv("HOME");
    if (!home || !*home)
        home = ".";
    size_t n = strlen(home) + 20;
    char *out = malloc(n);
    if (out)
        snprintf(out, n, "%s/.tinysh_history", home);
    return out;
}

static int builtin_history(const Command *cmd) {
    if (cmd->argc == 1) {
        line_history_print(stdout);
        return 0;
    }
    if (cmd->argc == 2 && strcmp(cmd->argv[1], "-c") == 0) {
        line_history_clear();
        return 0;
    }
    if (cmd->argc <= 3 &&
        (strcmp(cmd->argv[1], "-w") == 0 || strcmp(cmd->argv[1], "-r") == 0)) {
        int write = (strcmp(cmd->argv[1], "-w") == 0);
        char *owned = NULL;
        const char *path = (cmd->argc == 3) ? cmd->argv[2] : NULL;
        if (!path) {
            owned = default_history_path();
            path = owned;
        }
        if (!path) {
            fprintf(stderr, "tinysh: history: out of memory\n");
            return 1;
        }
        if (write) line_history_save(path);
        else line_history_load(path);
        free(owned);
        return 0;
    }
    fprintf(stderr, "tinysh: history: usage: history [-c | -w [file] | -r [file]]\n");
    return 1;
}

static int builtin_type(const Command *cmd) {
    int status = 0;
    for (int i = 1; i < cmd->argc; i++) {
        const char *name = cmd->argv[i];
        if (is_builtin(name)) {
            printf("%s is a tinysh builtin\n", name);
            continue;
        }
        const char *path = getenv("PATH");
        if (!path || !*path)
            path = "/usr/bin:/bin";
        char buf[PATH_MAX];
        int found = 0;
        const char *p = path;
        while (*p) {
            const char *colon = strchr(p, ':');
            size_t n = colon ? (size_t)(colon - p) : strlen(p);
            if (n == 0) {
                buf[0] = '.';
                buf[1] = '\0';
            } else if (n < sizeof(buf)) {
                memcpy(buf, p, n);
                buf[n] = '\0';
            } else {
                p = colon ? colon + 1 : p + strlen(p);
                continue;
            }
            char full[PATH_MAX];
            int r = snprintf(full, sizeof(full), "%s/%s", buf, name);
            if (r > 0 && (size_t)r < sizeof(full) && access(full, X_OK) == 0) {
                printf("%s is %s\n", name, full);
                found = 1;
                break;
            }
            if (!colon)
                break;
            p = colon + 1;
        }
        if (!found) {
            fprintf(stderr, "tinysh: type: %s: not found\n", name);
            status = 1;
        }
    }
    if (cmd->argc == 1)
        return 0;
    return status;
}

static void alias_print(const char *name, const char *value) {
    fputs("alias ", stdout);
    fputs(name, stdout);
    fputs("='", stdout);
    for (const char *p = value; *p; p++) {
        if (*p == '\'')
            fputs("'\\''", stdout);
        else
            fputc(*p, stdout);
    }
    fputs("'\n", stdout);
}

static char *alias_file_path(void) {
    const char *env = getenv("TINYSH_ALIASES");
    if (env && *env)
        return strdup(env);
    const char *home = getenv("HOME");
    if (!home || !*home)
        return NULL;
    size_t n = strlen(home) + sizeof "/.tinysh_aliases";
    char *path = malloc(n);
    if (path)
        snprintf(path, n, "%s/.tinysh_aliases", home);
    return path;
}

int alias_save(void) {
    char *path = alias_file_path();
    if (!path) {
        fprintf(stderr, "tinysh: alias: cannot determine alias file\n");
        return 1;
    }
    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "tinysh: alias: %s: %s\n", path, strerror(errno));
        free(path);
        return 1;
    }
    for (int i = 0; i < g_naliases; i++) {
        fputs("alias ", f);
        fputs(g_aliases[i].name, f);
        fputs("='", f);
        for (const char *p = g_aliases[i].value; *p; p++) {
            if (*p == '\'')
                fputs("'\\''", f);
            else
                fputc(*p, f);
        }
        fputs("'\n", f);
    }
    int status = ferror(f) ? 1 : 0;
    if (fclose(f) != 0)
        status = 1;
    free(path);
    return status;
}

/* Parse one alias value: '...' and "..." quoting with backslash escapes,
 * or a bare value that runs to the end of the line. */
static char *alias_parse_value(const char *v, int *ok) {
    *ok = 0;
    if (*v != '\'' && *v != '"') {
        size_t n = strlen(v);
        while (n && isspace((unsigned char)v[n - 1]))
            n--;
        char *out = strndup(v, n);
        if (out)
            *ok = 1;
        return out;
    }
    char *out = malloc(strlen(v) + 1);
    if (!out)
        return NULL;
    size_t len = 0;
    const char *q = v;
    while (*q) {
        if (*q == '\'') {
            q++;
            while (*q && *q != '\'')
                out[len++] = *q++;
            if (*q != '\'') {
                free(out);
                return NULL;
            }
            q++;
        } else if (*q == '"') {
            q++;
            while (*q && *q != '"') {
                if (*q == '\\' && (q[1] == '"' || q[1] == '\\'))
                    q++;
                out[len++] = *q++;
            }
            if (*q != '"') {
                free(out);
                return NULL;
            }
            q++;
        } else if (*q == '\\' && q[1]) {
            q++;
            out[len++] = *q++;
        } else if (isspace((unsigned char)*q)) {
            q++;
        } else {
            free(out);
            return NULL;
        }
    }
    out[len] = '\0';
    *ok = 1;
    return out;
}

/* Load one line of an alias file.  Only "alias NAME=VALUE" is accepted;
 * other shell code is rejected and never executed. */
static int alias_load_line(const char *path, int lineno, const char *line) {
    const char *p = line;
    while (*p && isspace((unsigned char)*p))
        p++;
    if (strncmp(p, "alias", 5) != 0 ||
        (p[5] != '\0' && !isspace((unsigned char)p[5]))) {
        fprintf(stderr, "tinysh: alias: %s:%d: only alias definitions are allowed\n",
                path, lineno);
        return 1;
    }
    p += 5;
    while (*p && isspace((unsigned char)*p))
        p++;
    const char *eq = strchr(p, '=');
    if (!eq || eq == p) {
        fprintf(stderr, "tinysh: alias: %s:%d: expected alias NAME=VALUE\n",
                path, lineno);
        return 1;
    }
    char *name = strndup(p, (size_t)(eq - p));
    if (!name)
        return 1;
    int ok = 0;
    char *value = alias_parse_value(eq + 1, &ok);
    int status = 0;
    if (!ok) {
        fprintf(stderr, "tinysh: alias: %s:%d: invalid alias value\n", path, lineno);
        status = 1;
    } else {
        status = alias_define(name, value);
    }
    free(value);
    free(name);
    return status;
}

int alias_load(void) {
    char *path = alias_file_path();
    if (!path)
        return 1;
    FILE *f = fopen(path, "r");
    if (!f) {
        free(path);
        return 0; /* no alias file yet is not an error */
    }
    char line[8192];
    int status = 0;
    int lineno = 0;
    while (fgets(line, sizeof line, f)) {
        lineno++;
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        const char *p = line;
        while (*p && isspace((unsigned char)*p))
            p++;
        if (!*p || *p == '#')
            continue;
        status |= alias_load_line(path, lineno, p);
    }
    fclose(f);
    free(path);
    return status;
}

static int builtin_alias(const Command *cmd) {
    if (cmd->argc == 1) {
        for (int i = 0; i < g_naliases; i++)
            alias_print(g_aliases[i].name, g_aliases[i].value);
        return 0;
    }
    int status = 0;
    int i = 1;
    for (; i < cmd->argc; i++) {
        const char *arg = cmd->argv[i];
        if (strcmp(arg, "--save") == 0) {
            status |= alias_save();
        } else if (strcmp(arg, "--load") == 0) {
            status |= alias_load();
        } else if (strcmp(arg, "--remove") == 0) {
            if (++i >= cmd->argc) {
                fprintf(stderr, "tinysh: alias: --remove requires a name\n");
                return 1;
            }
            status |= alias_remove(cmd->argv[i]);
        } else if (strcmp(arg, "-d") == 0) {
            if (++i >= cmd->argc) {
                fprintf(stderr, "tinysh: alias: -d requires a name\n");
                return 1;
            }
            status |= alias_remove(cmd->argv[i]);
        } else {
            break;
        }
    }
    for (; i < cmd->argc; i++) {
        const char *arg = cmd->argv[i];
        const char *eq = strchr(arg, '=');
        if (!eq) {
            const char *val = alias_get(arg);
            if (val) {
                alias_print(arg, val);
            } else {
                fprintf(stderr, "tinysh: alias: %s: not found\n", arg);
                status = 1;
            }
            continue;
        }
        size_t n = (size_t)(eq - arg);
        char *name = strndup(arg, n);
        if (!name) {
            status = 1;
            continue;
        }
        status |= alias_define(name, eq + 1);
        free(name);
    }
    return status;
}

static int builtin_unalias(const Command *cmd) {
    if (cmd->argc == 1) {
        fprintf(stderr, "tinysh: unalias: usage: unalias name...\n");
        return 1;
    }
    int status = 0;
    for (int i = 1; i < cmd->argc; i++)
        status |= alias_remove(cmd->argv[i]);
    return status;
}

static int builtin_echo(const Command *cmd) {
    int newline = 1;
    int i = 1;
    if (i < cmd->argc && strcmp(cmd->argv[i], "-n") == 0) {
        newline = 0;
        i++;
    }
    for (; i < cmd->argc; i++) {
        fputs(cmd->argv[i], stdout);
        if (i + 1 < cmd->argc)
            fputc(' ', stdout);
    }
    if (newline)
        fputc('\n', stdout);
    return ferror(stdout) ? 1 : 0;
}

static int run_source_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "tinysh: %s: %s\n", path, strerror(errno));
        return 1;
    }
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    int status = g_last_status;
    char *buf = NULL;
    size_t blen = 0, bcap = 0;
    while ((n = getline(&line, &cap, f)) >= 0) {
        if (g_return_requested) break;
        size_t need = blen + (size_t)n + 1;
        if (need > bcap) {
            size_t nc = bcap ? bcap * 2 : 256;
            while (nc < need) nc *= 2;
            char *tmp = realloc(buf, nc);
            if (!tmp) { free(buf); free(line); fclose(f); return 1; }
            buf = tmp; bcap = nc;
        }
        memcpy(buf + blen, line, (size_t)n);
        blen += (size_t)n;
        buf[blen] = '\0';
    }
    free(line);
    fclose(f);
    if (buf) {
        status = run_commands(buf, 0);
        free(buf);
    }
    return status;
}

int g_return_requested = 0;
static int g_source_depth = 0;
static int g_return_value = 0;

static int builtin_source(const Command *cmd) {
    if (cmd->argc < 2) {
        fprintf(stderr, "tinysh: %s: filename argument required\n", cmd->argv[0]);
        return 2;
    }
    g_source_depth++;
    int st = run_source_file(cmd->argv[1]);
    g_source_depth--;
    if (g_return_requested) {
        st = g_return_value;
        g_return_requested = 0;
        g_return_value = 0;
    }
    return st;
}

static int builtin_return(const Command *cmd) {
    int val = g_last_status;
    if (cmd->argc > 2) {
        fprintf(stderr, "tinysh: return: too many arguments\n");
        return 1;
    }
    if (cmd->argc == 2) {
        char *end = NULL;
        errno = 0;
        long v = strtol(cmd->argv[1], &end, 10);
        if (errno != 0 || !end || *end != '\0' || v < 0 || v > 255) {
            fprintf(stderr, "tinysh: return: %s: numeric argument required\n", cmd->argv[1]);
            return 2;
        }
        val = (int)v;
    }
    if (g_source_depth <= 0) {
        fprintf(stderr, "tinysh: return: can only `return' from a sourced script\n");
        return 1;
    }
    g_return_requested = 1;
    g_return_value = val;
    return val;
}

static void fmt_jiffies(long ticks, long hz, char *out, size_t n) {
    snprintf(out, n, "%ldm%ld.%03lds", ticks / (60 * hz), (ticks / hz) % 60,
             (long)((ticks % hz) * 1000 / hz));
}

static int builtin_times(void) {
    long ut = 0, st = 0, cut = 0, cst = 0;
    long hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0) hz = 100;
    FILE *f = fopen("/proc/self/stat", "r");
    if (f) {
        char buf[4096];
        if (fgets(buf, sizeof buf, f)) {
            char *p = strrchr(buf, ')');
            if (p) {
                p++;
                int field = 3;
                while (*p) {
                    while (*p == ' ') p++;
                    if (!*p) break;
                    char *e = p;
                    long v = strtol(p, &e, 10);
                    if (e == p) { p++; continue; }
                    if (field == 14) ut = v;
                    else if (field == 15) st = v;
                    else if (field == 16) cut = v;
                    else if (field == 17) cst = v;
                    p = e;
                    field++;
                }
            }
        }
        fclose(f);
    }
    char a[64], b[64], c[64], d[64];
    fmt_jiffies(ut, hz, a, sizeof a);
    fmt_jiffies(st, hz, b, sizeof b);
    fmt_jiffies(cut, hz, c, sizeof c);
    fmt_jiffies(cst, hz, d, sizeof d);
    printf("%s %s\n%s %s\n", a, b, c, d);
    return 0;
}

static void readonly_print(void) {
    for (int i = 0; i < g_nreadonly; i++) {
        const char *v = getenv(g_readonly[i]);
        if (v)
            printf("readonly %s='%s'\n", g_readonly[i], v);
        else
            printf("readonly %s\n", g_readonly[i]);
    }
}

static int builtin_readonly(const Command *cmd) {
    int print = (cmd->argc == 1);
    int status = 0;
    for (int i = 1; i < cmd->argc; i++) {
        const char *arg = cmd->argv[i];
        if (strcmp(arg, "-p") == 0) {
            print = 1;
            continue;
        }
        const char *eq = strchr(arg, '=');
        if (eq) {
            size_t n = (size_t)(eq - arg);
            char *name = strndup(arg, n);
            if (!name || !valid_name(name)) {
                fprintf(stderr, "tinysh: readonly: %s: not a valid identifier\n", arg);
                free(name);
                status = 1;
                continue;
            }
            if (!is_readonly(name))
                status |= set_variable(name, eq + 1, "readonly");
            status |= mark_readonly(name);
            free(name);
        } else if (valid_name(arg)) {
            status |= mark_readonly(arg);
        } else {
            fprintf(stderr, "tinysh: readonly: %s: not a valid identifier\n", arg);
            status = 1;
        }
    }
    if (print)
        readonly_print();
    return status;
}

static void dir_stack_print(void) {
    char cwd[PATH_MAX];
    const char *top = getcwd(cwd, sizeof cwd) ? cwd : "?";
    fputs(top, stdout);
    for (int i = dir_stack_len - 1; i >= 0; i--) {
        fputc(' ', stdout);
        fputs(dir_stack[i], stdout);
    }
    putchar('\n');
}

static int builtin_dirs(const Command *cmd) {
    int clear = 0;
    for (int i = 1; i < cmd->argc; i++) {
        if (strcmp(cmd->argv[i], "-c") == 0) clear = 1;
        else {
            fprintf(stderr, "tinysh: dirs: usage: dirs [-c]\n");
            return 2;
        }
    }
    if (clear) {
        dir_stack_clear();
        return 0;
    }
    dir_stack_print();
    return 0;
}

/* Resolve +N / -N stack indices. Returns index into dir_stack, or -1. */
static int dir_stack_index(const char *s) {
    if (!s || (*s != '+' && *s != '-'))
        return -1;
    char *end = NULL;
    errno = 0;
    long n = strtol(s + 1, &end, 10);
    if (errno != 0 || !end || *end != '\0' || n < 0 || n >= MAX_DIR_STACK)
        return -1;
    long idx = (*s == '+') ? n : (dir_stack_len - 1 - n);
    if (idx < 0 || idx >= dir_stack_len)
        return -1;
    return (int)idx;
}

static int builtin_pushd(const Command *cmd) {
    int nochdir = 0;
    int i = 1;
    while (i < cmd->argc && cmd->argv[i][0] == '-' &&
           strcmp(cmd->argv[i], "-") != 0) {
        if (strcmp(cmd->argv[i], "-n") == 0) nochdir = 1;
        else {
            fprintf(stderr, "tinysh: pushd: %s: invalid option\n", cmd->argv[i]);
            return 2;
        }
        i++;
    }
    if (cmd->argc - i > 1) {
        fprintf(stderr, "tinysh: pushd: too many arguments\n");
        return 1;
    }
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof cwd)) {
        fprintf(stderr, "tinysh: pushd: %s\n", strerror(errno));
        return 1;
    }

    if (i == cmd->argc) {
        if (dir_stack_len < 1) {
            fprintf(stderr, "tinysh: pushd: no other directory\n");
            return 1;
        }
        char *top = dir_stack[dir_stack_len - 1];
        dir_stack[dir_stack_len - 1] = strdup(cwd);
        if (cd_to(top, 0, 0) != 0) {
            free(dir_stack[dir_stack_len - 1]);
            dir_stack[dir_stack_len - 1] = top;
            return 1;
        }
        free(top);
    } else {
        const char *target = cmd->argv[i];
        int idx = dir_stack_index(target);
        if (idx >= 0) {
            /* Rotate stack so the chosen entry becomes current directory;
               the previous cwd becomes the new top of the stack. */
            char *chosen = strdup(dir_stack[idx]);
            char *saved = strdup(cwd);
            if (!chosen || !saved) {
                free(chosen);
                free(saved);
                return 1;
            }
            if (!nochdir && cd_to(chosen, 0, 0) != 0) {
                free(chosen);
                free(saved);
                return 1;
            }
            char *new_stack[MAX_DIR_STACK];
            int n = 0;
            for (int k = 0; k < dir_stack_len; k++) {
                if (k != idx)
                    new_stack[n++] = dir_stack[k];
            }
            new_stack[n++] = saved;
            memcpy(dir_stack, new_stack, (size_t)n * sizeof dir_stack[0]);
            dir_stack_len = n;
            free(chosen);
            dir_stack_print();
            return 0;
        }
        if (dir_stack_push(cwd) != 0)
            return 1;
        if (!nochdir && cd_to(target, 0, 0) != 0) {
            free(dir_stack[--dir_stack_len]);
            return 1;
        }
    }
    dir_stack_print();
    return 0;
}

static int builtin_popd(const Command *cmd) {
    int nochdir = 0;
    int idx = dir_stack_len - 1;
    for (int i = 1; i < cmd->argc; i++) {
        const char *arg = cmd->argv[i];
        if (strcmp(arg, "-n") == 0) nochdir = 1;
        else if (arg[0] == '+' || arg[0] == '-') {
            int k = dir_stack_index(arg);
            if (k < 0) {
                fprintf(stderr, "tinysh: popd: %s: bad index\n", arg);
                return 1;
            }
            idx = k;
        } else {
            fprintf(stderr, "tinysh: popd: %s: invalid argument\n", arg);
            return 2;
        }
    }
    if (dir_stack_len < 1) {
        fprintf(stderr, "tinysh: popd: directory stack empty\n");
        return 1;
    }
    char *chosen = dir_stack[idx];
    memmove(&dir_stack[idx], &dir_stack[idx + 1],
            (size_t)(dir_stack_len - idx - 1) * sizeof dir_stack[0]);
    dir_stack_len--;

    int status = 0;
    if (!nochdir)
        status = cd_to(chosen, 0, 0);
    free(chosen);
    dir_stack_print();
    return status;
}

static int builtin_ulimit(const Command *cmd) {
    static const struct {
        const char *name;
        int resource;
        const char *desc;
        int scale;
    } res[] = {
        { "-c", RLIMIT_CORE,    "core file size",       1024 },
        { "-d", RLIMIT_DATA,    "data seg size",        1024 },
        { "-f", RLIMIT_FSIZE,   "file size",            512  },
        { "-l", RLIMIT_MEMLOCK, "max locked memory",    1024 },
        { "-m", RLIMIT_RSS,     "max memory size",      1024 },
        { "-n", RLIMIT_NOFILE,  "open files",           1    },
        { "-s", RLIMIT_STACK,   "stack size",           1024 },
        { "-t", RLIMIT_CPU,     "cpu time (seconds)",   1    },
        { "-u", RLIMIT_NPROC,   "max user processes",   1    },
        { "-v", RLIMIT_AS,      "virtual memory",       1024 },
        { NULL, 0, NULL, 0 }
    };

    int hard = 0, soft = 1;
    int explicit_hard = 0, explicit_soft = 0;
    int i = 1;
    while (i < cmd->argc && cmd->argv[i][0] == '-' && cmd->argv[i][1] != '\0') {
        if (strcmp(cmd->argv[i], "-H") == 0) {
            hard = 1; soft = 0; explicit_hard = 1;
        } else if (strcmp(cmd->argv[i], "-S") == 0) {
            soft = 1; hard = 0; explicit_soft = 1;
        } else break;
        i++;
    }
    if (i < cmd->argc && strcmp(cmd->argv[i], "-a") == 0) {
        if (i + 1 < cmd->argc) {
            fprintf(stderr, "tinysh: ulimit: -a takes no value\n");
            return 1;
        }
        for (int k = 0; res[k].name; k++) {
            struct rlimit rl;
            if (getrlimit(res[k].resource, &rl) != 0)
                continue;
            rlim_t v = hard ? rl.rlim_max : rl.rlim_cur;
            printf("%-22s ", res[k].desc);
            if (v == RLIM_INFINITY) puts("unlimited");
            else printf("%llu\n", (unsigned long long)(v / (rlim_t)res[k].scale));
        }
        return 0;
    }
    const char *opt = NULL;
    int rindex = -1;
    if (i < cmd->argc) {
        opt = cmd->argv[i];
        for (int k = 0; res[k].name; k++) {
            if (strcmp(opt, res[k].name) == 0) { rindex = k; break; }
        }
        if (rindex < 0) {
            fprintf(stderr, "tinysh: ulimit: %s: invalid option\n", opt);
            return 2;
        }
        i++;
    }
    if (i > cmd->argc) {
        fprintf(stderr, "tinysh: ulimit: too many arguments\n");
        return 1;
    }
    if (rindex < 0) rindex = 3; /* default: -f file size */

    struct rlimit rl;
    if (getrlimit(res[rindex].resource, &rl) != 0) {
        fprintf(stderr, "tinysh: ulimit: %s\n", strerror(errno));
        return 1;
    }
    if (i == cmd->argc) {
        rlim_t v = hard ? rl.rlim_max : rl.rlim_cur;
        if (v == RLIM_INFINITY) puts("unlimited");
        else printf("%llu\n", (unsigned long long)(v / (rlim_t)res[rindex].scale));
        return 0;
    }

    rlim_t newval;
    if (strcmp(cmd->argv[i], "unlimited") == 0) {
        newval = RLIM_INFINITY;
    } else {
        char *end = NULL;
        errno = 0;
        unsigned long long u = strtoull(cmd->argv[i], &end, 10);
        if (errno != 0 || !end || *end != '\0') {
            fprintf(stderr, "tinysh: ulimit: %s: invalid number\n", cmd->argv[i]);
            return 1;
        }
        if (u > (unsigned long long)(RLIM_INFINITY / (rlim_t)res[rindex].scale))
            newval = RLIM_INFINITY;
        else
            newval = (rlim_t)u * (rlim_t)res[rindex].scale;
    }
    if (!explicit_hard && !explicit_soft) {
        rl.rlim_cur = newval;
        rl.rlim_max = newval;
    } else {
        if (soft) rl.rlim_cur = newval;
        if (hard) rl.rlim_max = newval;
    }
    if (setrlimit(res[rindex].resource, &rl) != 0) {
        fprintf(stderr, "tinysh: ulimit: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}

static int builtin_jobs(const Command *cmd) {
    for (int i = 1; i < cmd->argc; i++) {
        fprintf(stderr, "tinysh: jobs: %s: invalid option\n", cmd->argv[i]);
        return 2;
    }
    int found = 0;
    for (int i = 0; i < MAX_BG_JOBS; i++) {
        BgJob *j = &bg_jobs[i];
        if (j->state == BG_FREE)
            continue;
        found = 1;
        printf("[%d]  %s  %ld\n", i + 1,
               j->state == BG_DONE ? "Done" : "Running", (long)j->pid);
    }
    return found ? 0 : 1;
}

static int builtin_eval(const Command *cmd) {
    if (cmd->argc <= 1)
        return 0;
    size_t len = 0;
    for (int i = 1; i < cmd->argc; i++)
        len += strlen(cmd->argv[i]) + 1;
    char *s = malloc(len ? len : 1);
    if (!s)
        return 1;
    s[0] = '\0';
    size_t off = 0;
    for (int i = 1; i < cmd->argc; i++) {
        size_t n = strlen(cmd->argv[i]);
        memcpy(s + off, cmd->argv[i], n);
        off += n;
        if (i + 1 < cmd->argc)
            s[off++] = ' ';
        s[off] = '\0';
    }
    int st = run_commands(s, 0);
    free(s);
    return st;
}

static int builtin_exec(const Command *cmd) {
    if (cmd->argc == 1)
        return 0; /* redirect-only exec not supported; no-op */
    /* exec replaces the process; safe in a child (pipeline/subshell). */
    execvp(cmd->argv[1], &cmd->argv[1]);
    fprintf(stderr, "tinysh: exec: %s: %s\n", cmd->argv[1], strerror(errno));
    return errno == ENOENT ? 127 : 126;
}

static int builtin_command(const Command *cmd) {
    int i = 1;
    int cmd_v = 0;
    while (i < cmd->argc && cmd->argv[i][0] == '-') {
        if (strcmp(cmd->argv[i], "-v") == 0 || strcmp(cmd->argv[i], "-V") == 0) {
            cmd_v = 1;
            i++;
        } else if (strcmp(cmd->argv[i], "--") == 0) {
            i++;
            break;
        } else {
            break;
        }
    }
    if (i >= cmd->argc)
        return 0;
    if (cmd_v) {
        Command tmp;
        memset(&tmp, 0, sizeof tmp);
        tmp.argv[0] = "type";
        int n = 1;
        for (int j = i; j < cmd->argc && n < MAX_ARGS - 1; j++)
            tmp.argv[n++] = cmd->argv[j];
        tmp.argc = n;
        return builtin_type(&tmp);
    }
    /* Run external command in a child so the shell survives when used as a
       standalone builtin in the parent process. */
    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "tinysh: command: %s\n", strerror(errno));
        return 1;
    }
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGQUIT, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        execvp(cmd->argv[i], &cmd->argv[i]);
        fprintf(stderr, "tinysh: %s: %s\n", cmd->argv[i], strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }
    int st;
    pid_t r;
    do { r = waitpid(pid, &st, 0); } while (r < 0 && errno == EINTR);
    if (r < 0) return 1;
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return 1;
}

static int builtin_printf(const Command *cmd) {
    if (cmd->argc < 2) {
        fprintf(stderr, "tinysh: printf: usage: printf FORMAT [ARGS...]\n");
        return 2;
    }
    const char *fmt = cmd->argv[1];
    int argi = 2;
    int status = 0;
    int did = 0;
    do {
        int used = 0;
        for (const char *p = fmt; *p; p++) {
            if (*p == '\\') {
                p++;
                if (!*p) break;
                char c = *p;
                switch (c) {
                case 'n': fputc('\n', stdout); break;
                case 't': fputc('\t', stdout); break;
                case 'r': fputc('\r', stdout); break;
                case '\\': fputc('\\', stdout); break;
                case 'a': fputc('\a', stdout); break;
                case 'b': fputc('\b', stdout); break;
                case 'f': fputc('\f', stdout); break;
                case 'v': fputc('\v', stdout); break;
                case '0': {
                    int val = 0;
                    int n = 0;
                    while (n < 3 && p[1] >= '0' && p[1] <= '7') { p++; val = val * 8 + (*p - '0'); n++; }
                    fputc(val & 0xff, stdout);
                    break;
                }
                default: fputc('\\', stdout); fputc(c, stdout); break;
                }
                continue;
            }
            if (*p == '%') {
                p++;
                if (!*p) { fputc('%', stdout); break; }
                if (*p == '%') { fputc('%', stdout); continue; }
                /* skip simple width/flags */
                const char *spec = p;
                while (*spec == '-' || *spec == '+' || *spec == ' ' || *spec == '#' || *spec == '0')
                    spec++;
                while (*spec >= '0' && *spec <= '9') spec++;
                char conv = *spec;
                const char *arg = (argi < cmd->argc) ? cmd->argv[argi++] : (conv == 'c' ? "" : "0");
                if (argi - 1 >= 2 && argi - 1 < cmd->argc) used = 1;
                (void)used;
                if (conv == 's') {
                    fputs(arg ? arg : "", stdout);
                } else if (conv == 'd' || conv == 'i') {
                    char *end = NULL; errno = 0;
                    long long v = arg ? strtoll(arg, &end, 0) : 0;
                    (void)end; (void)errno;
                    fprintf(stdout, "%lld", v);
                } else if (conv == 'u') {
                    char *end = NULL; errno = 0;
                    unsigned long long v = arg ? strtoull(arg, &end, 0) : 0;
                    (void)end; (void)errno;
                    fprintf(stdout, "%llu", v);
                } else if (conv == 'x' || conv == 'X') {
                    char *end = NULL; errno = 0;
                    unsigned long long v = arg ? strtoull(arg, &end, 0) : 0;
                    (void)end; (void)errno;
                    if (conv == 'x') fprintf(stdout, "%llx", v); else fprintf(stdout, "%llX", v);
                } else if (conv == 'c') {
                    fputc((arg && arg[0]) ? arg[0] : '\0', stdout);
                } else {
                    fputc('%', stdout);
                    fputc(conv ? conv : '\0', stdout);
                }
                p = spec;
                if (!*p) { p--; break; }
                continue;
            }
            fputc(*p, stdout);
        }
        did++;
        if (ferror(stdout)) { status = 1; break; }
        /* bash repeats format if args remain */
        if (argi <= 2) break; /* no args consumed at all */
        if (argi > cmd->argc) break;
        if (argi == cmd->argc && did > 0 && used == 0) break;
    } while (argi < cmd->argc && did < 1024);
    return status;
}

static int builtin_read(const Command *cmd) {
    char *var = "REPLY";
    int raw = 0, silent = 0, prompt = 0, have_n = 0, have_t = 0;
    size_t maxchars = 0;
    int timeout_ms = -1;
    char delim = '\n';
    const char *pstr = NULL;
    int i = 1;
    for (; i < cmd->argc; i++) {
        const char *a = cmd->argv[i];
        if (strcmp(a, "-r") == 0) raw = 1;
        else if (strcmp(a, "-s") == 0) silent = 1;
        else if (strcmp(a, "-p") == 0 && i + 1 < cmd->argc) {
            prompt = 1;
            pstr = cmd->argv[++i];
        } else if (strcmp(a, "-d") == 0 && i + 1 < cmd->argc) {
            const char *d = cmd->argv[++i];
            delim = *d ? *d : '\0';
        } else if (strcmp(a, "-n") == 0 && i + 1 < cmd->argc) {
            char *end = NULL;
            errno = 0;
            long n = strtol(cmd->argv[++i], &end, 10);
            if (errno != 0 || !end || *end != '\0' || n < 0) {
                fprintf(stderr, "tinysh: read: %s: invalid number\n", cmd->argv[i]);
                return 2;
            }
            have_n = 1;
            maxchars = (size_t)n;
        } else if (strcmp(a, "-t") == 0 && i + 1 < cmd->argc) {
            char *end = NULL;
            errno = 0;
            double t = strtod(cmd->argv[++i], &end);
            if (errno != 0 || !end || *end != '\0' || t < 0) {
                fprintf(stderr, "tinysh: read: %s: invalid timeout\n", cmd->argv[i]);
                return 2;
            }
            double ms = t * 1000.0;
            if (ms > INT_MAX) ms = INT_MAX;
            have_t = 1;
            timeout_ms = (int)ms;
        } else if (a[0] == '-' && a[1] != '\0') {
            fprintf(stderr, "tinysh: read: %s: invalid option\n", a);
            return 2;
        } else {
            break;
        }
    }
    if (i < cmd->argc)
        var = cmd->argv[i];
    if (i + 1 < cmd->argc) {
        fprintf(stderr, "tinysh: read: too many arguments\n");
        return 1;
    }
    if (!valid_name(var)) {
        fprintf(stderr, "tinysh: read: %s: not a valid identifier\n", var);
        return 1;
    }
    if (is_readonly(var)) {
        fprintf(stderr, "tinysh: read: %s: readonly variable\n", var);
        return 1;
    }
    if (prompt && pstr) {
        fputs(pstr, stderr);
        fflush(stderr);
    }

    struct termios saved_term;
    int have_term = 0;
    if (silent && isatty(STDIN_FILENO)) {
        if (tcgetattr(STDIN_FILENO, &saved_term) == 0) {
            struct termios t = saved_term;
            t.c_lflag &= (tcflag_t)~ECHO;
            if (tcsetattr(STDIN_FILENO, TCSANOW, &t) == 0)
                have_term = 1;
        }
    }

    struct timespec deadline = {0, 0};
    if (have_t && clock_gettime(CLOCK_MONOTONIC, &deadline) == 0) {
        deadline.tv_sec += timeout_ms / 1000;
        deadline.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
        if (deadline.tv_nsec >= 1000000000L) {
            deadline.tv_sec++;
            deadline.tv_nsec -= 1000000000L;
        }
    }

    char buf[8192];
    size_t len = 0;
    int eof = 0, timedout = 0;
    while (len + 1 < sizeof buf && (!have_n || len < maxchars)) {
        int wait_ms = -1;
        if (have_t) {
            struct timespec now;
            if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) { timedout = 1; break; }
            long diff = (deadline.tv_sec - now.tv_sec) * 1000L +
                        (deadline.tv_nsec - now.tv_nsec) / 1000000L;
            if (diff <= 0) { timedout = 1; break; }
            wait_ms = diff > INT_MAX ? INT_MAX : (int)diff;
        }
        if (have_t) {
            struct pollfd pfd = { .fd = STDIN_FILENO, .events = POLLIN };
            int pr = poll(&pfd, 1, wait_ms);
            if (pr == 0) { timedout = 1; break; }
            if (pr < 0) {
                if (errno == EINTR) continue;
                eof = 1;
                break;
            }
        }
        char c;
        ssize_t r = read(STDIN_FILENO, &c, 1);
        if (r < 0) {
            if (errno == EINTR) continue;
            eof = 1;
            break;
        }
        if (r == 0) { eof = 1; break; }
        if (c == delim) break;
        if (!raw && c == '\\' && delim == '\n') {
            char c2;
            ssize_t r2 = read(STDIN_FILENO, &c2, 1);
            if (r2 > 0 && c2 != '\n') {
                if (len + 1 < sizeof buf) buf[len++] = c2;
                continue;
            }
            if (r2 == 0) eof = 1;
            break; /* backslash-newline continuation ends line */
        }
        buf[len++] = c;
    }
    if (silent && have_term)
        tcsetattr(STDIN_FILENO, TCSANOW, &saved_term);
    if (silent)
        fputc('\n', stderr);
    buf[len] = '\0';

    int status = set_variable(var, buf, "read");
    if (status != 0)
        return status;
    if (timedout)
        return 142;
    return eof && len == 0 ? 1 : 0;
}

static int test_unary(const char *op, const char *arg) {
    struct stat st;
    if (strcmp(op, "-z") == 0) return arg[0] == '\0';
    if (strcmp(op, "-n") == 0) return arg[0] != '\0';
    if (strcmp(op, "-e") == 0) return stat(arg, &st) == 0;
    if (strcmp(op, "-f") == 0) return stat(arg, &st) == 0 && S_ISREG(st.st_mode);
    if (strcmp(op, "-d") == 0) return stat(arg, &st) == 0 && S_ISDIR(st.st_mode);
    if (strcmp(op, "-r") == 0) return access(arg, R_OK) == 0;
    if (strcmp(op, "-w") == 0) return access(arg, W_OK) == 0;
    if (strcmp(op, "-x") == 0) return access(arg, X_OK) == 0;
    if (strcmp(op, "-s") == 0) return stat(arg, &st) == 0 && st.st_size > 0;
    if (strcmp(op, "-L") == 0 || strcmp(op, "-h") == 0) return lstat(arg, &st) == 0 && S_ISLNK(st.st_mode);
    if (strcmp(op, "-p") == 0) return stat(arg, &st) == 0 && S_ISFIFO(st.st_mode);
    if (strcmp(op, "-S") == 0) return stat(arg, &st) == 0 && S_ISSOCK(st.st_mode);
    if (strcmp(op, "-b") == 0) return stat(arg, &st) == 0 && S_ISBLK(st.st_mode);
    if (strcmp(op, "-c") == 0) return stat(arg, &st) == 0 && S_ISCHR(st.st_mode);
    return arg[0] != '\0';
}

static long long test_num(const char *s) {
    char *end = NULL; errno = 0;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || !end || *end != '\0') return 0;
    return v;
}

static int test_eval(char *const argv[], int argc) {
    if (argc == 0) return 0;
    if (argc == 1) return argv[0][0] != '\0';
    if (argc == 2) {
        if (strcmp(argv[0], "!") == 0) return !test_eval(&argv[1], 1);
        return test_unary(argv[0], argv[1]);
    }
    if (argc == 3) {
        const char *op = argv[1];
        if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0) return strcmp(argv[0], argv[2]) == 0;
        if (strcmp(op, "!=") == 0) return strcmp(argv[0], argv[2]) != 0;
        if (strcmp(op, "-eq") == 0) return test_num(argv[0]) == test_num(argv[2]);
        if (strcmp(op, "-ne") == 0) return test_num(argv[0]) != test_num(argv[2]);
        if (strcmp(op, "-lt") == 0) return test_num(argv[0]) < test_num(argv[2]);
        if (strcmp(op, "-le") == 0) return test_num(argv[0]) <= test_num(argv[2]);
        if (strcmp(op, "-gt") == 0) return test_num(argv[0]) > test_num(argv[2]);
        if (strcmp(op, "-ge") == 0) return test_num(argv[0]) >= test_num(argv[2]);
    }
    if (strcmp(argv[0], "!") == 0) return !test_eval(&argv[1], argc - 1);
    /* fallback: non-empty string */
    return argv[0][0] != '\0';
}

static int test_eval(char *const argv[], int argc);

static int test_eval_expr(char *const argv[], int argc, int *consumed) {
    if (argc <= 0) { *consumed = 0; return 0; }
    int neg = 0;
    int i = 0;
    while (i < argc && strcmp(argv[i], "!") == 0) { neg ^= 1; i++; }
    int val = 0;
    int used = 0;
    if (i >= argc) { val = 0; used = i; }
    else if (strcmp(argv[i], "(") == 0) {
        int depth = 0, j = i;
        for (; j < argc; j++) {
            if (strcmp(argv[j], "(") == 0) depth++;
            else if (strcmp(argv[j], ")") == 0) { depth--; if (depth == 0) break; }
        }
        if (j >= argc) { val = 0; used = argc; }
        else { int inner = 0; val = test_eval_expr(argv + i + 1, j - (i + 1), &inner); used = j + 1; (void)inner; }
    } else if (i + 2 < argc && (strcmp(argv[i+1], "=")==0 || strcmp(argv[i+1],"==")==0 || strcmp(argv[i+1],"!=")==0 || strcmp(argv[i+1],"-eq")==0 || strcmp(argv[i+1],"-ne")==0 || strcmp(argv[i+1],"-lt")==0 || strcmp(argv[i+1],"-le")==0 || strcmp(argv[i+1],"-gt")==0 || strcmp(argv[i+1],"-ge")==0)) {
        val = test_eval(argv + i, 3);
        used = i + 3;
    } else if (i + 1 < argc && argv[i][0] == '-' && argv[i][1] != '\0' && argv[i][2] == '\0') {
        val = test_eval(argv + i, 2);
        used = i + 2;
    } else {
        val = argv[i][0] != '\0';
        used = i + 1;
    }
    if (neg) val = !val;
    *consumed = used;
    return val;
}

static int test_eval_full(char *const argv[], int argc) {
    if (argc == 0) return 0;
    int pos = 0;
    int val = 0;
    int used = 0;
    val = test_eval_expr(argv, argc, &used);
    pos = used;
    while (pos < argc) {
        if (strcmp(argv[pos], "-a") == 0) {
            int rhs = 0; int u2 = 0;
            rhs = test_eval_expr(argv + pos + 1, argc - pos - 1, &u2);
            val = val && rhs;
            pos = pos + 1 + u2;
        } else if (strcmp(argv[pos], "-o") == 0) {
            int rhs = 0; int u2 = 0;
            rhs = test_eval_expr(argv + pos + 1, argc - pos - 1, &u2);
            val = val || rhs;
            pos = pos + 1 + u2;
        } else {
            /* unknown token: treat as value */
            val = argv[pos][0] != '\0';
            pos++;
        }
    }
    return val;
}

static int builtin_test(const Command *cmd) {
    int argc = cmd->argc;
    char *const *argv = cmd->argv;
    int name_is_bracket = (argc > 0 && strcmp(argv[0], "[") == 0);
    if (name_is_bracket) {
        if (argc < 2 || strcmp(argv[argc - 1], "]") != 0) {
            fprintf(stderr, "tinysh: [: missing ']'\\n");
            return 2;
        }
        argc--; /* drop ] */
    }
    /* skip command name */
    return test_eval_full(argv + 1, argc - 1) ? 0 : 1;
}

static int builtin_umask(const Command *cmd) {
    if (cmd->argc == 1) {
        mode_t m = umask(0);
        umask(m);
        printf("%04o\n", (unsigned)m);
        return 0;
    }
    if (cmd->argc == 2) {
        const char *s = cmd->argv[1];
        if (strcmp(s, "-S") == 0) {
            mode_t m = umask(0); umask(m);
            mode_t p = (~m) & 0777;
            char out[16]; int n = 0;
            const char rwx[] = "rwx";
            for (int who = 0; who < 3; who++) {
                out[n++] = "ugo"[who]; out[n++] = '=';
                int shift = (2 - who) * 3;
                for (int bit = 0; bit < 3; bit++) if (p & (1u << (shift + (2 - bit)))) out[n++] = rwx[bit];
                if (who < 2) out[n++] = ',';
            }
            out[n] = '\0';
            puts(out);
            return 0;
        }
        char *end = NULL;
        errno = 0;
        long v = strtol(s, &end, 8);
        if (errno != 0 || !end || *end != '\0' || v < 0 || v > 0777) {
            fprintf(stderr, "tinysh: umask: %s: invalid mode\n", s);
            return 1;
        }
        umask((mode_t)v);
        return 0;
    }
    fprintf(stderr, "tinysh: umask: too many arguments\n");
    return 1;
}

static int g_opt_errexit = 0;
static int g_opt_nounset = 0;
static int g_opt_xtrace = 0;

static int builtin_set(const Command *cmd) {
    if (cmd->argc == 1) {
        for (char **e = environ; *e; e++) puts(*e);
        return 0;
    }
    int status = 0;
    for (int i = 1; i < cmd->argc; i++) {
        const char *a = cmd->argv[i];
        if (strcmp(a, "-e") == 0) g_opt_errexit = 1;
        else if (strcmp(a, "+e") == 0) g_opt_errexit = 0;
        else if (strcmp(a, "-u") == 0) g_opt_nounset = 1;
        else if (strcmp(a, "+u") == 0) g_opt_nounset = 0;
        else if (strcmp(a, "-x") == 0) g_opt_xtrace = 1;
        else if (strcmp(a, "+x") == 0) g_opt_xtrace = 0;
        else if (strcmp(a, "--") == 0) break;
        else {
            fprintf(stderr, "tinysh: set: %s: unsupported option\n", a);
            status = 1;
        }
    }
    return status;
}

/* ------------------------------------------------------------------ *
 * State time travel: checkpoints of shell state (cwd, environment,
 * aliases, directory stack, umask) with undo, redo, and diff preview.
 * ------------------------------------------------------------------ */
#define MAX_SNAPSHOTS 64

typedef struct {
    char *label;
    char *cwd;
    char **env;       /* NULL-terminated array of owned "NAME=VALUE" */
    char **anames;    /* owned alias names */
    char **avalues;   /* owned alias values (may be NULL) */
    int naliases;
    char **dirs;      /* owned directory stack entries */
    int ndirs;
    char **ronames;   /* owned readonly variable names */
    int nreadonly;
    mode_t umask;
    time_t when;
} StateSnapshot;

static StateSnapshot g_undo_stack[MAX_SNAPSHOTS];
static int g_undo_len = 0;
static StateSnapshot g_redo_stack[MAX_SNAPSHOTS];
static int g_redo_len = 0;

static StateSnapshot state_capture(const char *label) {
    StateSnapshot s;
    memset(&s, 0, sizeof s);
    s.label = strdup(label ? label : "");

    char cwd[PATH_MAX];
    s.cwd = strdup(getcwd(cwd, sizeof cwd) ? cwd : ".");

    size_t nenv = 0;
    for (char **e = environ; *e; e++)
        nenv++;
    s.env = calloc(nenv + 1, sizeof *s.env);
    if (s.env) {
        size_t k = 0;
        for (char **e = environ; *e; e++) {
            s.env[k] = strdup(*e);
            if (s.env[k])
                k++;
        }
        s.env[k] = NULL;
    }

    if (g_naliases > 0) {
        s.anames = calloc((size_t)g_naliases, sizeof *s.anames);
        s.avalues = calloc((size_t)g_naliases, sizeof *s.avalues);
        if (s.anames && s.avalues) {
            for (int i = 0; i < g_naliases; i++) {
                s.anames[i] = strdup(g_aliases[i].name);
                s.avalues[i] = g_aliases[i].value ? strdup(g_aliases[i].value) : NULL;
                if (s.anames[i])
                    s.naliases++;
            }
        }
    }
    if (dir_stack_len > 0) {
        s.dirs = calloc((size_t)dir_stack_len, sizeof *s.dirs);
        if (s.dirs) {
            for (int i = 0; i < dir_stack_len; i++) {
                s.dirs[i] = strdup(dir_stack[i]);
                if (s.dirs[i])
                    s.ndirs++;
            }
        }
    }
    if (g_nreadonly > 0) {
        s.ronames = calloc((size_t)g_nreadonly, sizeof *s.ronames);
        if (s.ronames) {
            for (int i = 0; i < g_nreadonly; i++) {
                s.ronames[i] = strdup(g_readonly[i]);
                if (s.ronames[i])
                    s.nreadonly++;
            }
        }
    }
    s.umask = umask(0);
    umask(s.umask);
    s.when = time(NULL);
    return s;
}

static void state_free(StateSnapshot *s) {
    free(s->label);
    free(s->cwd);
    if (s->env) {
        for (size_t i = 0; s->env[i]; i++)
            free(s->env[i]);
        free(s->env);
    }
    for (int i = 0; i < s->naliases; i++) {
        free(s->anames[i]);
        free(s->avalues[i]);
    }
    free(s->anames);
    free(s->avalues);
    for (int i = 0; i < s->ndirs; i++)
        free(s->dirs[i]);
    free(s->dirs);
    for (int i = 0; i < s->nreadonly; i++)
        free(s->ronames[i]);
    free(s->ronames);
    memset(s, 0, sizeof *s);
}

static void state_push(StateSnapshot *stack, int *len, StateSnapshot s) {
    if (*len >= MAX_SNAPSHOTS) {
        state_free(&stack[0]);
        memmove(stack, stack + 1, (size_t)(MAX_SNAPSHOTS - 1) * sizeof stack[0]);
        (*len)--;
    }
    stack[(*len)++] = s;
}

static void state_clear_redo(void) {
    for (int i = 0; i < g_redo_len; i++)
        state_free(&g_redo_stack[i]);
    g_redo_len = 0;
}

static const char *state_env_get(const StateSnapshot *s, const char *name) {
    if (!s->env)
        return NULL;
    size_t n = strlen(name);
    for (size_t i = 0; s->env[i]; i++) {
        const char *e = s->env[i];
        if (strncmp(e, name, n) == 0 && e[n] == '=')
            return e + n + 1;
    }
    return NULL;
}

static const char *state_alias_get(const StateSnapshot *s, const char *name) {
    for (int i = 0; i < s->naliases; i++) {
        if (strcmp(s->anames[i], name) == 0)
            return s->avalues[i];
    }
    return NULL;
}

static int state_restore(const StateSnapshot *s) {
    if (s->cwd && chdir(s->cwd) != 0)
        fprintf(stderr, "tinysh: state restore: %s: %s\n", s->cwd, strerror(errno));

    clearenv();
    if (s->env) {
        for (size_t i = 0; s->env[i]; i++) {
            const char *eq = strchr(s->env[i], '=');
            if (!eq)
                continue;
            char *name = strndup(s->env[i], (size_t)(eq - s->env[i]));
            if (name) {
                setenv(name, eq + 1, 1);
                free(name);
            }
        }
    }
    if (s->cwd)
        setenv("PWD", s->cwd, 1);

    for (int i = 0; i < g_naliases; i++)
        free(g_aliases[i].value);
    g_naliases = 0;
    for (int i = 0; i < s->naliases; i++) {
        if (g_naliases >= MAX_ALIASES)
            break;
        snprintf(g_aliases[g_naliases].name, sizeof g_aliases[g_naliases].name,
                 "%s", s->anames[i]);
        g_aliases[g_naliases].value = s->avalues[i] ? strdup(s->avalues[i]) : NULL;
        g_naliases++;
    }

    dir_stack_clear();
    for (int i = 0; i < s->ndirs; i++) {
        if (dir_stack_push(s->dirs[i]) != 0)
            break;
    }
    for (int i = 0; i < g_nreadonly; i++)
        free(g_readonly[i]);
    g_nreadonly = 0;
    for (int i = 0; i < s->nreadonly; i++) {
        if (mark_readonly(s->ronames[i]) != 0)
            break;
    }
    umask(s->umask);
    return 0;
}

/* Print the state changes needed to go from a to b. */
static int state_diff(const StateSnapshot *a, const StateSnapshot *b) {
    int changes = 0;
    if (a->cwd && b->cwd && strcmp(a->cwd, b->cwd) != 0) {
        printf("  cwd: %s -> %s\n", a->cwd, b->cwd);
        changes++;
    }
    if (a->env) {
        for (size_t i = 0; a->env[i]; i++) {
            const char *eq = strchr(a->env[i], '=');
            if (!eq)
                continue;
            size_t n = (size_t)(eq - a->env[i]);
            char *name = strndup(a->env[i], n);
            if (!name)
                continue;
            const char *v = state_env_get(b, name);
            if (!v) {
                printf("  - %.*s (was '%s')\n", (int)n, a->env[i], eq + 1);
                changes++;
            } else if (strcmp(v, eq + 1) != 0) {
                printf("  ~ %.*s: '%s' -> '%s'\n", (int)n, a->env[i], eq + 1, v);
                changes++;
            }
            free(name);
        }
    }
    if (b->env) {
        for (size_t i = 0; b->env[i]; i++) {
            const char *eq = strchr(b->env[i], '=');
            if (!eq)
                continue;
            size_t n = (size_t)(eq - b->env[i]);
            char *name = strndup(b->env[i], n);
            if (!name)
                continue;
            if (!state_env_get(a, name)) {
                printf("  + %s\n", b->env[i]);
                changes++;
            }
            free(name);
        }
    }
    for (int i = 0; i < a->naliases; i++) {
        const char *v = state_alias_get(b, a->anames[i]);
        const char *old = a->avalues[i];
        if (!v) {
            printf("  - alias %s\n", a->anames[i]);
            changes++;
        } else if ((!old && v) || (old && strcmp(old, v) != 0)) {
            printf("  ~ alias %s: %s -> %s\n", a->anames[i], old ? old : "", v);
            changes++;
        }
    }
    for (int i = 0; i < b->naliases; i++) {
        if (!state_alias_get(a, b->anames[i])) {
            printf("  + alias %s=%s\n", b->anames[i], b->avalues[i] ? b->avalues[i] : "");
            changes++;
        }
    }
    for (int i = 0; i < a->nreadonly; i++) {
        int found = 0;
        for (int j = 0; j < b->nreadonly; j++) {
            if (strcmp(a->ronames[i], b->ronames[j]) == 0) { found = 1; break; }
        }
        if (!found) {
            printf("  - readonly %s\n", a->ronames[i]);
            changes++;
        }
    }
    for (int i = 0; i < b->nreadonly; i++) {
        int found = 0;
        for (int j = 0; j < a->nreadonly; j++) {
            if (strcmp(b->ronames[i], a->ronames[j]) == 0) { found = 1; break; }
        }
        if (!found) {
            printf("  + readonly %s\n", b->ronames[i]);
            changes++;
        }
    }
    if (a->ndirs != b->ndirs) {
        printf("  dirs: %d -> %d\n", a->ndirs, b->ndirs);
        changes++;
    }
    if (a->umask != b->umask) {
        printf("  umask: %04o -> %04o\n", (unsigned)a->umask, (unsigned)b->umask);
        changes++;
    }
    return changes;
}

static int state_is_mutating_line(const char *line) {
    static const char *const mutators[] = {
        "cd", "pushd", "popd", "dirs", "export", "unset", "readonly",
        "alias", "unalias", "umask", "read", "set", "source", ".",
        "eval", "exec", "checkpoint", NULL
    };
    const char *p = line;
    while (*p && isspace((unsigned char)*p))
        p++;
    const char *start = p;
    while (*p && !isspace((unsigned char)*p) && *p != ';' &&
           *p != '|' && *p != '&')
        p++;
    size_t n = (size_t)(p - start);
    for (int i = 0; mutators[i]; i++) {
        if (strlen(mutators[i]) == n && strncmp(start, mutators[i], n) == 0)
            return 1;
    }
    if (strchr(line, '=') != NULL)
        return 1;
    return 0;
}

void state_auto_checkpoint(const char *line) {
    if (!state_is_mutating_line(line))
        return;
    state_push(g_undo_stack, &g_undo_len, state_capture(line));
    state_clear_redo();
}

static int builtin_checkpoint(const Command *cmd) {
    const char *label = (cmd->argc > 1) ? cmd->argv[1] : "checkpoint";
    state_push(g_undo_stack, &g_undo_len, state_capture(label));
    state_clear_redo();
    printf("checkpoint #%d saved: %s\n", g_undo_len, label);
    return 0;
}

static int builtin_snapshots(const Command *cmd) {
    if (cmd->argc > 1) {
        fprintf(stderr, "tinysh: snapshots: too many arguments\n");
        return 1;
    }
    for (int i = 0; i < g_undo_len; i++) {
        const StateSnapshot *s = &g_undo_stack[i];
        printf("%3d  %-20s  %s\n", i + 1,
               s->label && *s->label ? s->label : "(state)",
               s->cwd ? s->cwd : "?");
    }
    printf("%d checkpoint(s), %d redo step(s) pending\n", g_undo_len, g_redo_len);
    return 0;
}

static int builtin_undo(const Command *cmd) {
    int preview = 0;
    long n = 1;
    for (int i = 1; i < cmd->argc; i++) {
        const char *a = cmd->argv[i];
        if (strcmp(a, "--preview") == 0 || strcmp(a, "-n") == 0) preview = 1;
        else {
            char *end = NULL;
            errno = 0;
            long v = strtol(a, &end, 10);
            if (errno != 0 || !end || *end != '\0' || v < 1) {
                fprintf(stderr, "tinysh: undo: %s: invalid argument\n", a);
                return 2;
            }
            n = v;
        }
    }
    if (g_undo_len < 1) {
        puts("undo: nothing to undo");
        return 1;
    }
    if (n > g_undo_len)
        n = g_undo_len;

    StateSnapshot before = state_capture(NULL);
    if (preview) {
        const StateSnapshot *dest = &g_undo_stack[g_undo_len - (int)n];
        printf("undo %ld preview -> %s:\n", n, dest->label ? dest->label : "(state)");
        int c = state_diff(&before, dest);
        if (!c) puts("  (no state changes)");
        state_free(&before);
        return 0;
    }

    const char *label = g_undo_stack[g_undo_len - (int)n].label;
    for (int k = g_undo_len - 1; k >= g_undo_len - (int)n; k--) {
        StateSnapshot cur = state_capture("redo");
        state_restore(&g_undo_stack[k]);
        state_push(g_redo_stack, &g_redo_len, cur);
    }
    StateSnapshot after = state_capture(NULL);
    printf("undo %ld -> %s\n", n, label && *label ? label : "(state)");
    int c = state_diff(&before, &after);
    if (!c) puts("  (no state changes)");
    state_free(&before);
    state_free(&after);
    for (int k = g_undo_len - (int)n; k < g_undo_len; k++)
        state_free(&g_undo_stack[k]);
    g_undo_len -= (int)n;
    return 0;
}

static int builtin_redo(const Command *cmd) {
    int preview = 0;
    long n = 1;
    for (int i = 1; i < cmd->argc; i++) {
        const char *a = cmd->argv[i];
        if (strcmp(a, "--preview") == 0 || strcmp(a, "-n") == 0) preview = 1;
        else {
            char *end = NULL;
            errno = 0;
            long v = strtol(a, &end, 10);
            if (errno != 0 || !end || *end != '\0' || v < 1) {
                fprintf(stderr, "tinysh: redo: %s: invalid argument\n", a);
                return 2;
            }
            n = v;
        }
    }
    if (g_redo_len < 1) {
        puts("redo: nothing to redo");
        return 1;
    }
    if (n > g_redo_len)
        n = g_redo_len;

    StateSnapshot before = state_capture(NULL);
    if (preview) {
        const StateSnapshot *dest = &g_redo_stack[g_redo_len - 1];
        printf("redo %ld preview -> %s:\n", n, dest->label ? dest->label : "(state)");
        int c = state_diff(&before, dest);
        if (!c) puts("  (no state changes)");
        state_free(&before);
        return 0;
    }

    for (long step = 0; step < n; step++) {
        StateSnapshot target = g_redo_stack[--g_redo_len];
        StateSnapshot cur = state_capture("undo");
        state_restore(&target);
        state_push(g_undo_stack, &g_undo_len, cur);
        state_free(&target);
    }
    StateSnapshot after = state_capture(NULL);
    printf("redo %ld\n", n);
    int c = state_diff(&before, &after);
    if (!c) puts("  (no state changes)");
    state_free(&before);
    state_free(&after);
    return 0;
}

static const struct {
    const char *name;
    const char *usage;
} help_topics[] = {
    { ":",          ":  (no-op, returns 0)" },
    { ".",          ". FILE [ARG...]   (execute a script in this shell)" },
    { "[",          "[ EXPR ]   (alias for test; requires closing ])" },
    { "alias",      "alias [NAME[=VALUE]...] [--save|--load|--remove NAME]" },
    { "cd",         "cd [-L|-P] [DIR|-]   (set OLDPWD and PWD)" },
    { "command",    "command [-v|-V] NAME [ARG...]" },
    { "dirs",       "dirs [-c]   (show or clear the directory stack)" },
    { "echo",       "echo [-n] [ARG...]" },
    { "eval",       "eval [STRING...]   (concatenate and run as commands)" },
    { "exec",       "exec COMMAND [ARG...]   (replace the shell process)" },
    { "exit",       "exit [CODE]   (default: last status)" },
    { "export",     "export [NAME[=VALUE]...]" },
    { "false",      "false   (return status 1)" },
    { "help",       "help [BUILTIN]   (show general help or a builtin's usage)" },
    { "history",    "history [-c | -w [FILE] | -r [FILE]]" },
    { "jobs",       "jobs   (list tracked background jobs)" },
    { "popd",       "popd [-n] [+N|-N]   (pop directory stack and chdir)" },
    { "printf",     "printf FORMAT [ARG...]   (%s %d %i %u %c %%- \\n \\t \\0nnn)" },
    { "pushd",      "pushd [-n] [DIR|+N|-N]   (push directory stack and chdir)" },
    { "pwd",        "pwd [-L|-P]" },
    { "read",       "read [-r] [-s] [-p PROMPT] [-d DELIM] [-n N] [-t SEC] [VAR]" },
    { "readonly",   "readonly [-p] [NAME[=VALUE]...]   (cannot be changed or unset)" },
    { "return",     "return [CODE]   (return from a sourced script)" },
    { "set",        "set [-e|+e] [-u|+u] [-x|+x]" },
    { "source",     "source FILE [ARG...]   (same as .)" },
    { "test",       "test EXPR   (-z -n -e -f -d -r -w -x -s -L -p -S -b -c, = != -eq -ne -lt -le -gt -ge, ! -a -o ( ))" },
    { "times",      "times   (shell and child CPU times from /proc)" },
    { "true",       "true   (return status 0)" },
    { "type",       "type NAME..." },
    { "ulimit",     "ulimit [-H|-S] [-a|-c|-d|-f|-l|-m|-n|-s|-t|-u|-v] [N|unlimited]" },
    { "umask",      "umask [-S] [OCTAL]" },
    { "unalias",    "unalias NAME..." },
    { "unset",      "unset NAME..." },
    { "wait",       "wait [PID...]   (wait for background jobs)" },
    { "undo",       "undo [N|--preview]   (restore shell state N checkpoints back)" },
    { "redo",       "redo [N|--preview]   (reapply undone shell state)" },
    { "snapshots",  "snapshots   (list state checkpoints and pending redo steps)" },
    { "checkpoint", "checkpoint [LABEL]   (save a manual state checkpoint)" },
    { NULL, NULL }
};

static int builtin_help(const Command *cmd) {
    if (cmd->argc > 1) {
        for (int i = 1; i < cmd->argc; i++) {
            const char *name = cmd->argv[i];
            int found = 0;
            for (int k = 0; help_topics[k].name; k++) {
                if (strcmp(help_topics[k].name, name) == 0) {
                    printf("%s\n", help_topics[k].usage);
                    found = 1;
                    break;
                }
            }
            if (!found) {
                fprintf(stderr, "tinysh: help: no help for '%s'\n", name);
                return 1;
            }
        }
        return 0;
    }
    puts("tinysh - a small bash-flavoured shell");
    puts("");
    puts("Usage:   tinysh [-c command] [script]");
    puts("Syntax:  cmd arg... | cmd... > file 2>&1 &  ;  &&  ||");
    puts("         'single' \"double\" quotes, \\ escapes, $VAR, ${VAR}, $?, $$, $!, ~");
    puts("         $(command) substitution, < > >> 2> 2>> 2>&1 &>, globbing * ? []");
    puts("Builtins:");
    for (int i = 0; g_builtin_names[i]; i++) {
        if (i % 8 == 0) fputs("  ", stdout);
        printf("%-10s", g_builtin_names[i]);
        if (i % 8 == 7 || !g_builtin_names[i + 1]) putchar('\n');
    }
    puts("Run 'help NAME' for usage of a builtin.");
    puts("Aliases: alias NAME='cmd', alias --save|--load|--remove NAME");
    puts("         file: $TINYSH_ALIASES or ~/.tinysh_aliases (auto-loaded in REPL)");
    puts("Assignments: NAME=value, export NAME=value, unset NAME");
    puts("Prompt:  PS1 (default: \\w \\$), PS2 (default: '> '); supports \\w \\W \\u \\h \\H \\$ \\n \\t \\! \\[ \\]");
    puts("History: up/down, Ctrl-R search, autosuggestions (Right/Ctrl-F/End)");
    puts("         persisted in $TINYSH_HISTORY or ~/.tinysh_history");
    puts("Edit:    fish-style colours; NO_COLOR disables colours and suggestions");
    puts("Options: --help  --version");
    return 0;
}

int run_builtin(const Command *cmd) {
    if (!cmd->argv[0])
        return 0;
    const char *name = cmd->argv[0];
    if (strcmp(name, ":") == 0 || strcmp(name, "true") == 0)
        return 0;
    if (strcmp(name, "false") == 0)
        return 1;
    if (strcmp(name, "cd") == 0)
        return builtin_cd(cmd);
    if (strcmp(name, "pwd") == 0)
        return builtin_pwd(cmd);
    if (strcmp(name, "exit") == 0)
        return builtin_exit(cmd);
    if (strcmp(name, "export") == 0)
        return builtin_export(cmd);
    if (strcmp(name, "unset") == 0)
        return builtin_unset(cmd);
    if (strcmp(name, "history") == 0)
        return builtin_history(cmd);
    if (strcmp(name, "help") == 0)
        return builtin_help(cmd);
    if (strcmp(name, "wait") == 0)
        return builtin_wait(cmd);
    if (strcmp(name, "type") == 0)
        return builtin_type(cmd);
    if (strcmp(name, "alias") == 0)
        return builtin_alias(cmd);
    if (strcmp(name, "unalias") == 0)
        return builtin_unalias(cmd);
    if (strcmp(name, "echo") == 0)
        return builtin_echo(cmd);
    if (strcmp(name, "eval") == 0)
        return builtin_eval(cmd);
    if (strcmp(name, "exec") == 0)
        return builtin_exec(cmd);
    if (strcmp(name, "source") == 0 || strcmp(name, ".") == 0)
        return builtin_source(cmd);
    if (strcmp(name, "command") == 0)
        return builtin_command(cmd);
    if (strcmp(name, "printf") == 0)
        return builtin_printf(cmd);
    if (strcmp(name, "read") == 0)
        return builtin_read(cmd);
    if (strcmp(name, "test") == 0 || strcmp(name, "[") == 0)
        return builtin_test(cmd);
    if (strcmp(name, "set") == 0)
        return builtin_set(cmd);
    if (strcmp(name, "umask") == 0)
        return builtin_umask(cmd);
    if (strcmp(name, "times") == 0)
        return builtin_times();
    if (strcmp(name, "readonly") == 0)
        return builtin_readonly(cmd);
    if (strcmp(name, "return") == 0)
        return builtin_return(cmd);
    if (strcmp(name, "pushd") == 0)
        return builtin_pushd(cmd);
    if (strcmp(name, "popd") == 0)
        return builtin_popd(cmd);
    if (strcmp(name, "dirs") == 0)
        return builtin_dirs(cmd);
    if (strcmp(name, "ulimit") == 0)
        return builtin_ulimit(cmd);
    if (strcmp(name, "jobs") == 0)
        return builtin_jobs(cmd);
    if (strcmp(name, "undo") == 0)
        return builtin_undo(cmd);
    if (strcmp(name, "redo") == 0)
        return builtin_redo(cmd);
    if (strcmp(name, "snapshots") == 0)
        return builtin_snapshots(cmd);
    if (strcmp(name, "checkpoint") == 0)
        return builtin_checkpoint(cmd);
    return 127;
}

static int apply_redirects(const Command *cmd) {
    for (int i = 0; i < cmd->nredirs; i++) {
        const Redirect *r = &cmd->redirs[i];

        if (r->kind == REDIR_DUP) {
            if (dup2(r->dup_fd, r->fd) < 0) {
                fprintf(stderr, "tinysh: dup2: %s\n", strerror(errno));
                return -1;
            }
            continue;
        }

        int flags = O_RDONLY;
        if (r->kind == REDIR_OUT)
            flags = O_WRONLY | O_CREAT | (r->append ? O_APPEND : O_TRUNC);

        int fd = open(r->file, flags, 0666);
        if (fd < 0) {
            fprintf(stderr, "tinysh: %s: %s\n", r->file, strerror(errno));
            return -1;
        }

        if (r->kind == REDIR_OUT && r->fd < 0) {
            int ok = dup2(fd, STDOUT_FILENO) >= 0 &&
                     dup2(fd, STDERR_FILENO) >= 0;
            if (fd != STDOUT_FILENO && fd != STDERR_FILENO)
                close(fd);
            if (!ok) {
                fprintf(stderr, "tinysh: dup2: %s\n", strerror(errno));
                return -1;
            }
        } else {
            if (dup2(fd, r->fd) < 0) {
                fprintf(stderr, "tinysh: dup2: %s\n", strerror(errno));
                close(fd);
                return -1;
            }
            if (fd != r->fd)
                close(fd);
        }
    }
    return 0;
}

static void redirect_end(int saved[3]) {
    fflush(NULL);
    for (int i = 0; i < 3; i++) {
        if (saved[i] >= 0) {
            if (dup2(saved[i], i) < 0) {
                /* nothing sensible to do here */
            }
            close(saved[i]);
            saved[i] = -1;
        }
    }
}

static int redirect_begin(const Command *cmd, int saved[3]) {
    saved[0] = -1;
    saved[1] = -1;
    saved[2] = -1;
    if (cmd->nredirs == 0)
        return 0;

    fflush(NULL);
    for (int i = 0; i < 3; i++) {
        saved[i] = dup(i);
        if (saved[i] < 0) {
            fprintf(stderr, "tinysh: dup: %s\n", strerror(errno));
            redirect_end(saved);
            return -1;
        }
    }
    if (apply_redirects(cmd) < 0) {
        redirect_end(saved);
        return -1;
    }
    return 0;
}

static void reset_child_signals(void) {
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);
}

static int wait_one(pid_t pid, int *signaled) {
    int st;
    pid_t r;
    if (signaled)
        *signaled = 0;
    do {
        r = waitpid(pid, &st, 0);
    } while (r < 0 && errno == EINTR);

    if (r < 0)
        return 1;
    return status_from_wait(st, signaled);
}

static void reap_background(void) {
    int saved = errno;
    int st;
    pid_t r;
    while ((r = waitpid(-1, &st, WNOHANG)) > 0)
        bg_mark(r, st);
    errno = saved;
}

int run_pipeline(Command cmds[], int n, int background) {
    if (n <= 0)
        return 0;

    reap_background();

    if (n == 1 && !background && cmds[0].argc > 0 &&
        all_assignments(&cmds[0])) {
        int saved[3];
        if (redirect_begin(&cmds[0], saved) < 0)
            return 1;
        int status = apply_assignments(&cmds[0]);
        redirect_end(saved);
        return status;
    }

    if (n == 1 && !background && cmds[0].argv[0] &&
        is_builtin(cmds[0].argv[0])) {
        int saved[3];
        if (redirect_begin(&cmds[0], saved) < 0)
            return 1;
        int status = run_builtin(&cmds[0]);
        redirect_end(saved);
        return status;
    }

    int prev_fd = -1;
    int pfd[2] = {-1, -1};
    pid_t pids[MAX_CMDS];

    for (int i = 0; i < n; i++) {
        if (i < n - 1 && pipe(pfd) < 0) {
            fprintf(stderr, "tinysh: pipe: %s\n", strerror(errno));
            if (prev_fd != -1)
                close(prev_fd);
            if (!background) {
                for (int j = 0; j < i; j++)
                    waitpid(pids[j], NULL, 0);
            }
            return 1;
        }

        pid_t pid = fork();
        if (pid < 0) {
            fprintf(stderr, "tinysh: fork: %s\n", strerror(errno));
            if (prev_fd != -1)
                close(prev_fd);
            if (i < n - 1) {
                close(pfd[0]);
                close(pfd[1]);
            }
            if (!background) {
                for (int j = 0; j < i; j++)
                    waitpid(pids[j], NULL, 0);
            }
            return 1;
        }

        if (pid == 0) {
            reset_child_signals();
            if (background)
                setpgid(0, 0);
            if (prev_fd != -1) {
                if (dup2(prev_fd, STDIN_FILENO) < 0)
                    _exit(1);
                close(prev_fd);
            }
            if (i < n - 1) {
                close(pfd[0]);
                if (dup2(pfd[1], STDOUT_FILENO) < 0)
                    _exit(1);
                close(pfd[1]);
            }
            if (apply_redirects(&cmds[i]) < 0)
                _exit(1);
            if (!cmds[i].argv[0])
                _exit(0);
            if (is_builtin(cmds[i].argv[0])) {
                int st = run_builtin(&cmds[i]);
                fflush(NULL);
                _exit(st);
            }
            execvp(cmds[i].argv[0], cmds[i].argv);
            int err = errno;
            fprintf(stderr, "tinysh: %s: %s\n", cmds[i].argv[0],
                    strerror(err));
            _exit(err == ENOENT ? 127 : 126);
        }

        pids[i] = pid;
        if (background) {
            setpgid(pid, pid);
            bg_record(pid);
        }
        if (prev_fd != -1)
            close(prev_fd);
        if (i < n - 1) {
            close(pfd[1]);
            prev_fd = pfd[0];
        }
    }

    if (prev_fd != -1)
        close(prev_fd);

    if (background) {
        static int job_counter = 1;
        g_last_bg_pid = (long)pids[n - 1];
        if (g_interactive) {
            fprintf(stderr, "[%d] %ld\n", job_counter++, (long)pids[n - 1]);
            fflush(stderr);
        }
        return 0;
    }

    int status = 0;
    int signaled = 0;
    int last_signaled = 0;
    for (int i = 0; i < n; i++) {
        int s = wait_one(pids[i], &signaled);
        if (i == n - 1) {
            status = s;
            last_signaled = signaled;
        }
    }
    if (last_signaled && isatty(STDOUT_FILENO)) {
        putchar('\n');
        fflush(stdout);
    }
    return status;
}

void shell_signals(void) {
    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
}
