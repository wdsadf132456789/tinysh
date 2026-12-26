#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "line.h"
#include "tinysh.h"

extern char **environ;

int g_last_status = 0;
int g_exit_requested = 0;
int g_interactive = 0;
long g_last_bg_pid = 0;

static const char *const builtins[] = {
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
    for (int i = 0; builtins[i]; i++) {
        if (strcmp(name, builtins[i]) == 0)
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
        if (setenv(name, value, 1) != 0) {
            fprintf(stderr, "tinysh: setenv: %s: %s\n", name,
                    strerror(errno));
            status = 1;
        }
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

static int builtin_cd(const Command *cmd) {
    if (cmd->argc > 2) {
        fprintf(stderr, "tinysh: cd: too many arguments\n");
        return 1;
    }

    char oldcwd[PATH_MAX];
    int have_old = getcwd(oldcwd, sizeof oldcwd) != NULL;

    const char *target;
    int print_target = 0;
    if (cmd->argc == 1) {
        target = getenv("HOME");
        if (!target) {
            fprintf(stderr, "tinysh: cd: HOME not set\n");
            return 1;
        }
    } else if (strcmp(cmd->argv[1], "-") == 0) {
        target = getenv("OLDPWD");
        if (!target) {
            fprintf(stderr, "tinysh: cd: OLDPWD not set\n");
            return 1;
        }
        print_target = 1;
    } else {
        target = cmd->argv[1];
    }

    if (chdir(target) != 0) {
        fprintf(stderr, "tinysh: cd: %s: %s\n", target, strerror(errno));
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
    return 0;
}

static int builtin_pwd(void) {
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof cwd)) {
        fprintf(stderr, "tinysh: pwd: %s\n", strerror(errno));
        return 1;
    }
    printf("%s\n", cwd);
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
            if (setenv(name, eq + 1, 1) != 0) {
                fprintf(stderr, "tinysh: export: %s: %s\n", name,
                        strerror(errno));
                status = 1;
            }
            free(name);
        } else if (valid_name(arg)) {
            const char *v = getenv(arg);
            if (v && setenv(arg, v, 1) != 0) {
                fprintf(stderr, "tinysh: export: %s: %s\n", arg,
                        strerror(errno));
                status = 1;
            }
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
        if (unsetenv(cmd->argv[i]) != 0) {
            fprintf(stderr, "tinysh: unset: %s: %s\n", cmd->argv[i],
                    strerror(errno));
            status = 1;
        }
    }
    return status;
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
    fprintf(stderr, "tinysh: history: usage: history [-c]\n");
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
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        const char *p = line;
        while (*p && isspace((unsigned char)*p))
            p++;
        if (!*p || *p == '#')
            continue;
        status |= run_commands(p, 0);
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

static int builtin_source(const Command *cmd) {
    if (cmd->argc < 2) {
        fprintf(stderr, "tinysh: %s: filename argument required\n", cmd->argv[0]);
        return 2;
    }
    return run_source_file(cmd->argv[1]);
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
    int i = 1;
    int raw = 0;
    int prompt = 0;
    const char *pstr = NULL;
    for (; i < cmd->argc; i++) {
        if (strcmp(cmd->argv[i], "-r") == 0) raw = 1;
        else if (strcmp(cmd->argv[i], "-p") == 0 && i + 1 < cmd->argc) { prompt = 1; pstr = cmd->argv[++i]; }
        else if (cmd->argv[i][0] == '-' && cmd->argv[i][1] != '\0') {
            /* ignore unknown flags minimally */
        } else break;
    }
    if (i < cmd->argc) var = cmd->argv[i];
    if (!valid_name(var)) {
        fprintf(stderr, "tinysh: read: %s: not a valid identifier\n", var);
        return 1;
    }
    if (prompt && pstr) {
        fputs(pstr, stderr);
        fflush(stderr);
    }
    char buf[8192];
    size_t len = 0;
    int eof = 0;
    while (len + 1 < sizeof buf) {
        char c;
        ssize_t r = read(STDIN_FILENO, &c, 1);
        if (r < 0) {
            if (errno == EINTR) continue;
            return 1;
        }
        if (r == 0) { eof = 1; break; }
        if (c == '\n') break;
        if (!raw && c == '\\') {
            char c2;
            ssize_t r2 = read(STDIN_FILENO, &c2, 1);
            if (r2 > 0 && c2 != '\n') { buf[len++] = c2; continue; }
            if (r2 == 0) { eof = 1; break; }
            if (r2 > 0) break; /* backslash-newline continuation ends line */
        }
        buf[len++] = c;
    }
    buf[len] = '\0';
    if (setenv(var, buf, 1) != 0) return 1;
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

static int builtin_test(const Command *cmd) {
    int argc = cmd->argc;
    char *const *argv = cmd->argv;
    int name_is_bracket = (argc > 0 && strcmp(argv[0], "[") == 0);
    if (name_is_bracket) {
        if (argc < 2 || strcmp(argv[argc - 1], "]") != 0) {
            fprintf(stderr, "tinysh: [: missing ']'\n");
            return 2;
        }
        argc--; /* drop ] */
    }
    /* skip command name */
    return test_eval(argv + 1, argc - 1) ? 0 : 1;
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

static int builtin_help(void) {
    puts("tinysh - a small bash-flavoured shell");
    puts("");
    puts("Usage:   tinysh [-c command] [script]");
    puts("Syntax:  cmd arg... | cmd... > file 2>&1 &  ;  &&  ||");
    puts("         'single' \"double\" quotes, \\ escapes, $VAR, ${VAR}, $?, $$, $!, ~");
    puts("         $(command) substitution, < > >> 2> 2>> 2>&1 &>, globbing * ? []");
    puts("Builtins: : . [ cd pwd exit export unset history help wait type alias unalias");
    puts("          echo printf read test eval exec source command umask set true false");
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
        return builtin_pwd();
    if (strcmp(name, "exit") == 0)
        return builtin_exit(cmd);
    if (strcmp(name, "export") == 0)
        return builtin_export(cmd);
    if (strcmp(name, "unset") == 0)
        return builtin_unset(cmd);
    if (strcmp(name, "history") == 0)
        return builtin_history(cmd);
    if (strcmp(name, "help") == 0)
        return builtin_help();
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
