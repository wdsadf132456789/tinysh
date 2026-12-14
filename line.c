#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>
#include "line.h"

#define HIST_MAX 1000
#define EDIT_MAX 4096

#define C_RESET   "\033[0m"
#define C_OK      "\033[32m"
#define C_BAD     "\033[31m"
#define C_STR     "\033[33m"
#define C_VAR     "\033[36m"
#define C_OP      "\033[35m"
#define C_COMMENT "\033[90m"
#define C_SUGGEST "\033[90m"

static const char *const complete_builtins[] = {
    "cd", "pwd", "exit", "export", "unset",
    "history", "help", "wait", "type", "true", "false", NULL
};

static int g_color = 1;

static char *g_hist[HIST_MAX];
static int g_hist_len = 0;

void line_history_add(const char *line) {
    if (!line || !*line)
        return;
    if (g_hist_len > 0 && strcmp(g_hist[g_hist_len - 1], line) == 0)
        return;

    if (g_hist_len == HIST_MAX) {
        free(g_hist[0]);
        memmove(g_hist, g_hist + 1, (size_t)(HIST_MAX - 1) * sizeof g_hist[0]);
        g_hist_len--;
    }
    char *copy = strdup(line);
    if (copy)
        g_hist[g_hist_len++] = copy;
}

void line_history_load(const char *path) {
    if (!path)
        return;
    FILE *f = fopen(path, "r");
    if (!f)
        return;

    char *buf = NULL;
    size_t cap = 0;
    ssize_t n;
    while ((n = getline(&buf, &cap, f)) >= 0) {
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
            buf[--n] = '\0';
        if (n > 0)
            line_history_add(buf);
    }
    free(buf);
    fclose(f);
}

void line_history_save(const char *path) {
    if (!path)
        return;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return;
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        return;
    }
    for (int i = 0; i < g_hist_len; i++)
        fprintf(f, "%s\n", g_hist[i]);
    fclose(f);
}

void line_history_print(FILE *out) {
    for (int i = 0; i < g_hist_len; i++)
        fprintf(out, "%5d  %s\n", i + 1, g_hist[i]);
}

void line_history_clear(void) {
    for (int i = 0; i < g_hist_len; i++)
        free(g_hist[i]);
    g_hist_len = 0;
}

int line_history_count(void) {
    return g_hist_len;
}

typedef struct {
    char buf[EDIT_MAX];
    int len;
    int pos;
    int hist_index;
    char saved[EDIT_MAX];
    int saved_len;
    int search_active;
    int search_match;
    char search_query[EDIT_MAX];
} Editor;

enum {
    KEY_UP = 1000,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_DELETE,
    KEY_IGNORE = -2
};

static void write_all(int fd, const char *s, size_t n) {
    while (n > 0) {
        ssize_t w = write(fd, s, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return;
        }
        s += w;
        n -= (size_t)w;
    }
}

static void out_str(int fd, const char *s) {
    write_all(fd, s, strlen(s));
}

static void bell(void) {
    out_str(STDOUT_FILENO, "\a");
}

static void editor_insert_str(Editor *e, const char *s);

static int is_op_char(unsigned char c) {
    return c == '|' || c == '&' || c == ';' || c == '<' || c == '>';
}

static int is_name_char(unsigned char c) {
    return c == '_' || isalnum(c);
}

/* True for NAME=value words, so they are not mistaken for commands. */
static int is_assignment_word(const char *s, int n) {
    int i = 0;
    if (n <= 0 || !(s[0] == '_' || isalpha((unsigned char)s[0])))
        return 0;
    while (i < n && s[i] != '=') {
        if (!is_name_char((unsigned char)s[i]))
            return 0;
        i++;
    }
    return i < n && s[i] == '=';
}

#define CMD_CACHE 64

typedef struct {
    char name[64];
    signed char ok;
} CmdCache;

static CmdCache cmd_cache[CMD_CACHE];
static int cmd_cache_next;

static int command_in_path(const char *name) {
    for (int i = 0; complete_builtins[i]; i++) {
        if (strcmp(name, complete_builtins[i]) == 0)
            return 1;
    }

    if (strchr(name, '/') != NULL)
        return access(name, X_OK) == 0;

    const char *path = getenv("PATH");
    if (!path)
        return 0;

    size_t nlen = strlen(name);
    const char *p = path;
    for (;;) {
        const char *colon = strchr(p, ':');
        size_t dlen = colon ? (size_t)(colon - p) : strlen(p);
        char buf[PATH_MAX];

        if (dlen + 1 + nlen < sizeof buf) {
            if (dlen == 0) {
                memcpy(buf, name, nlen + 1);
            } else {
                memcpy(buf, p, dlen);
                buf[dlen] = '/';
                memcpy(buf + dlen + 1, name, nlen + 1);
            }
            if (access(buf, X_OK) == 0)
                return 1;
        }
        if (!colon)
            break;
        p = colon + 1;
    }
    return 0;
}

static int command_exists(const char *name) {
    if (!name || !*name)
        return 0;

    int n = (int)strlen(name);
    if (n < (int)sizeof cmd_cache[0].name) {
        for (int i = 0; i < CMD_CACHE; i++) {
            if (cmd_cache[i].name[0] &&
                strcmp(cmd_cache[i].name, name) == 0)
                return cmd_cache[i].ok;
        }
    }

    int ok = command_in_path(name);

    if (n < (int)sizeof cmd_cache[0].name) {
        CmdCache *c = &cmd_cache[cmd_cache_next++ % CMD_CACHE];
        snprintf(c->name, sizeof c->name, "%s", name);
        c->ok = (signed char)(ok ? 1 : 0);
    }
    return ok;
}

static void color(const char *code) {
    if (g_color)
        out_str(STDOUT_FILENO, code);
}

/* Draw the line with fish-like colours: commands green/red, strings yellow,
   variables cyan, operators magenta, comments grey. */
static void render_line(const char *buf, int len) {
    if (!g_color) {
        write_all(STDOUT_FILENO, buf, (size_t)len);
        return;
    }

    int i = 0;
    int cmdpos = 1;

    while (i < len) {
        unsigned char c = (unsigned char)buf[i];

        if (c == ' ' || c == '\t') {
            write_all(STDOUT_FILENO, buf + i, 1);
            i++;
            continue;
        }

        if (c == '#' &&
            (i == 0 || isspace((unsigned char)buf[i - 1]) ||
             is_op_char((unsigned char)buf[i - 1]))) {
            color(C_COMMENT);
            write_all(STDOUT_FILENO, buf + i, (size_t)(len - i));
            color(C_RESET);
            return;
        }

        if (c == '\\') {
            int n = (i + 1 < len) ? 2 : 1;
            color(C_STR);
            write_all(STDOUT_FILENO, buf + i, (size_t)n);
            color(C_RESET);
            i += n;
            continue;
        }

        if (c == '\'' || c == '"') {
            char quote = (char)c;
            int j = i;
            color(C_STR);
            write_all(STDOUT_FILENO, buf + j, 1);
            j++;
            while (j < len) {
                if (quote == '"' && buf[j] == '\\' && j + 1 < len) {
                    write_all(STDOUT_FILENO, buf + j, 2);
                    j += 2;
                    continue;
                }
                if (buf[j] == quote) {
                    write_all(STDOUT_FILENO, buf + j, 1);
                    j++;
                    break;
                }
                if (quote == '"' && buf[j] == '$') {
                    int k = j + 1;
                    if (k < len && buf[k] == '{') {
                        k++;
                        while (k < len && buf[k] != '}')
                            k++;
                        if (k < len)
                            k++;
                    } else if (k < len &&
                               (buf[k] == '?' || buf[k] == '$' ||
                                buf[k] == '!' || buf[k] == '#' ||
                                buf[k] == '@' || buf[k] == '*' ||
                                isdigit((unsigned char)buf[k]))) {
                        k++;
                    } else {
                        while (k < len && is_name_char((unsigned char)buf[k]))
                            k++;
                    }
                    color(C_VAR);
                    write_all(STDOUT_FILENO, buf + j, (size_t)(k - j));
                    color(C_STR);
                    j = k;
                    continue;
                }
                write_all(STDOUT_FILENO, buf + j, 1);
                j++;
            }
            color(C_RESET);
            i = j;
            cmdpos = 0;
            continue;
        }

        if (c == '$') {
            int j = i + 1;
            if (j < len && buf[j] == '{') {
                j++;
                while (j < len && buf[j] != '}')
                    j++;
                if (j < len)
                    j++;
            } else if (j < len &&
                       (buf[j] == '?' || buf[j] == '$' || buf[j] == '!' ||
                        buf[j] == '#' || buf[j] == '@' || buf[j] == '*' ||
                        isdigit((unsigned char)buf[j]))) {
                j++;
            } else {
                while (j < len && is_name_char((unsigned char)buf[j]))
                    j++;
            }
            color(C_VAR);
            write_all(STDOUT_FILENO, buf + i, (size_t)(j - i));
            color(C_RESET);
            i = j;
            cmdpos = 0;
            continue;
        }

        if (c == '~' &&
            (i == 0 || isspace((unsigned char)buf[i - 1]) ||
             is_op_char((unsigned char)buf[i - 1]) || buf[i - 1] == '=')) {
            int j = i + 1;
            while (j < len && buf[j] != '/' &&
                   !isspace((unsigned char)buf[j]) &&
                   !is_op_char((unsigned char)buf[j]) &&
                   buf[j] != '\'' && buf[j] != '"')
                j++;
            color(C_VAR);
            write_all(STDOUT_FILENO, buf + i, (size_t)(j - i));
            color(C_RESET);
            i = j;
            cmdpos = 0;
            continue;
        }

        if (is_op_char(c)) {
            int j = i;
            int redirect = 0;
            while (j < len && is_op_char((unsigned char)buf[j])) {
                if (buf[j] == '<' || buf[j] == '>')
                    redirect = 1;
                j++;
            }
            color(C_OP);
            write_all(STDOUT_FILENO, buf + i, (size_t)(j - i));
            color(C_RESET);
            cmdpos = redirect ? 0 : 1;
            i = j;
            continue;
        }

        int j = i;
        while (j < len && !isspace((unsigned char)buf[j]) &&
               !is_op_char((unsigned char)buf[j]) &&
               buf[j] != '\'' && buf[j] != '"' && buf[j] != '$' &&
               buf[j] != '\\' && buf[j] != '#')
            j++;

        if (j == i) {
            write_all(STDOUT_FILENO, buf + i, 1);
            i++;
            continue;
        }

        if (cmdpos) {
            int all_digits = 1;
            for (int k = i; k < j; k++) {
                if (!isdigit((unsigned char)buf[k]))
                    all_digits = 0;
            }
            if (all_digits && j < len &&
                (buf[j] == '<' || buf[j] == '>')) {
                /* fd prefix for a redirection, e.g. 2> */
                write_all(STDOUT_FILENO, buf + i, (size_t)(j - i));
                i = j;
                continue;
            }

            if (is_assignment_word(buf + i, j - i)) {
                /* NAME=value: keep looking for the command word. */
                write_all(STDOUT_FILENO, buf + i, (size_t)(j - i));
                i = j;
                continue;
            }

            char name[PATH_MAX];
            int n = j - i;
            if (n >= (int)sizeof name)
                n = (int)sizeof name - 1;
            memcpy(name, buf + i, (size_t)n);
            name[n] = '\0';

            int ok = command_exists(name);
            color(ok ? C_OK : C_BAD);
            write_all(STDOUT_FILENO, buf + i, (size_t)(j - i));
            color(C_RESET);
            i = j;
            cmdpos = 0;
            continue;
        }

        write_all(STDOUT_FILENO, buf + i, (size_t)(j - i));
        i = j;
    }
}

/* Most recent history entry that extends the current line. */
static int suggestion_for(const Editor *e, char *out, size_t cap) {
    if (!g_color || e->len == 0 || e->pos != e->len ||
        e->hist_index != -1 || e->search_active)
        return 0;
    if (cap == 0)
        return 0;

    for (int i = g_hist_len - 1; i >= 0; i--) {
        size_t hl = strlen(g_hist[i]);
        if (hl <= (size_t)e->len)
            continue;
        if (strncmp(g_hist[i], e->buf, (size_t)e->len) != 0)
            continue;

        size_t n = hl - (size_t)e->len;
        if (n >= cap)
            n = cap - 1;
        memcpy(out, g_hist[i] + e->len, n);
        out[n] = '\0';
        return (int)n;
    }
    return 0;
}

static void redraw(const char *prompt, const Editor *e) {
    out_str(STDOUT_FILENO, "\r");

    char search_prompt[EDIT_MAX + 64];
    if (e->search_active) {
        snprintf(search_prompt, sizeof search_prompt,
                 "(reverse-i-search)`%s': ", e->search_query);
        out_str(STDOUT_FILENO, search_prompt);
    } else {
        out_str(STDOUT_FILENO, prompt);
    }

    render_line(e->buf, e->len);

    char sugg[EDIT_MAX];
    int slen = suggestion_for(e, sugg, sizeof sugg);
    if (slen > 0) {
        color(C_SUGGEST);
        write_all(STDOUT_FILENO, sugg, (size_t)slen);
        color(C_RESET);
    }

    out_str(STDOUT_FILENO, "\033[K");

    int back = e->len + slen - e->pos;
    if (back > 0) {
        char tmp[32];
        int n = snprintf(tmp, sizeof tmp, "\033[%dD", back);
        if (n > 0)
            write_all(STDOUT_FILENO, tmp, (size_t)n);
    }
}

static int accept_suggestion(Editor *e, const char *prompt) {
    char sugg[EDIT_MAX];
    int n = suggestion_for(e, sugg, sizeof sugg);
    if (n <= 0)
        return 0;
    editor_insert_str(e, sugg);
    redraw(prompt, e);
    return 1;
}

static int editor_insert(Editor *e, char c) {
    if (e->len >= EDIT_MAX - 1)
        return -1;
    memmove(e->buf + e->pos + 1, e->buf + e->pos,
            (size_t)(e->len - e->pos));
    e->buf[e->pos] = c;
    e->pos++;
    e->len++;
    e->buf[e->len] = '\0';
    return 0;
}

static void editor_insert_str(Editor *e, const char *s) {
    size_t n = strlen(s);
    if (n > (size_t)(EDIT_MAX - 1 - e->len))
        return;
    memmove(e->buf + e->pos + (int)n, e->buf + e->pos,
            (size_t)(e->len - e->pos));
    memcpy(e->buf + e->pos, s, n);
    e->pos += (int)n;
    e->len += (int)n;
    e->buf[e->len] = '\0';
}

static void editor_set(Editor *e, const char *s) {
    size_t n = strlen(s);
    if (n > (size_t)(EDIT_MAX - 1))
        n = EDIT_MAX - 1;
    memcpy(e->buf, s, n);
    e->len = (int)n;
    e->pos = e->len;
    e->buf[e->len] = '\0';
}

static void delete_before(Editor *e) {
    if (e->pos <= 0) {
        bell();
        return;
    }
    memmove(e->buf + e->pos - 1, e->buf + e->pos,
            (size_t)(e->len - e->pos));
    e->pos--;
    e->len--;
    e->buf[e->len] = '\0';
}

static void delete_at(Editor *e) {
    if (e->pos >= e->len) {
        bell();
        return;
    }
    memmove(e->buf + e->pos, e->buf + e->pos + 1,
            (size_t)(e->len - e->pos - 1));
    e->len--;
    e->buf[e->len] = '\0';
}

static void kill_to_start(Editor *e) {
    if (e->pos == 0)
        return;
    memmove(e->buf, e->buf + e->pos, (size_t)(e->len - e->pos));
    e->len -= e->pos;
    e->pos = 0;
    e->buf[e->len] = '\0';
}

static void kill_to_end(Editor *e) {
    if (e->pos == e->len)
        return;
    e->len = e->pos;
    e->buf[e->len] = '\0';
}

static void kill_word(Editor *e) {
    int start = e->pos;
    while (start > 0 && isspace((unsigned char)e->buf[start - 1]))
        start--;
    while (start > 0 && !isspace((unsigned char)e->buf[start - 1]))
        start--;
    if (start == e->pos) {
        bell();
        return;
    }
    memmove(e->buf + start, e->buf + e->pos,
            (size_t)(e->len - e->pos));
    e->len -= e->pos - start;
    e->pos = start;
    e->buf[e->len] = '\0';
}

static void hist_prev(Editor *e) {
    if (g_hist_len == 0) {
        bell();
        return;
    }
    if (e->hist_index == -1) {
        memcpy(e->saved, e->buf, (size_t)e->len);
        e->saved_len = e->len;
        e->hist_index = g_hist_len - 1;
    } else if (e->hist_index > 0) {
        e->hist_index--;
    } else {
        bell();
        return;
    }
    editor_set(e, g_hist[e->hist_index]);
}

static void hist_next(Editor *e) {
    if (e->hist_index == -1) {
        bell();
        return;
    }
    e->hist_index++;
    if (e->hist_index >= g_hist_len) {
        e->hist_index = -1;
        e->saved[e->saved_len] = '\0';
        editor_set(e, e->saved);
        return;
    }
    editor_set(e, g_hist[e->hist_index]);
}

typedef struct {
    char **v;
    size_t n;
    size_t cap;
} Matches;

static void matches_free(Matches *m) {
    for (size_t i = 0; i < m->n; i++)
        free(m->v[i]);
    free(m->v);
    m->v = NULL;
    m->n = 0;
    m->cap = 0;
}

static int matches_add(Matches *m, const char *s) {
    for (size_t i = 0; i < m->n; i++) {
        if (strcmp(m->v[i], s) == 0)
            return 0;
    }
    if (m->n == m->cap) {
        size_t cap = m->cap ? m->cap * 2 : 16;
        char **v = realloc(m->v, cap * sizeof *v);
        if (!v)
            return -1;
        m->v = v;
        m->cap = cap;
    }
    char *copy = strdup(s);
    if (!copy)
        return -1;
    m->v[m->n++] = copy;
    return 0;
}

static void complete_commands(Matches *m, const char *prefix, size_t plen) {
    for (int i = 0; complete_builtins[i]; i++) {
        if (strncmp(complete_builtins[i], prefix, plen) == 0)
            matches_add(m, complete_builtins[i]);
    }

    const char *path = getenv("PATH");
    if (!path)
        return;
    char *copy = strdup(path);
    if (!copy)
        return;

    char *save = NULL;
    for (char *dir = strtok_r(copy, ":", &save); dir;
         dir = strtok_r(NULL, ":", &save)) {
        if (!*dir)
            dir = ".";
        DIR *d = opendir(dir);
        if (!d)
            continue;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.' &&
                (plen == 0 || prefix[0] != '.'))
                continue;
            if (strncmp(de->d_name, prefix, plen) != 0)
                continue;
            char full[PATH_MAX];
            int n = snprintf(full, sizeof full, "%s/%s", dir, de->d_name);
            if (n < 0 || (size_t)n >= sizeof full)
                continue;
            if (access(full, X_OK) == 0)
                matches_add(m, de->d_name);
        }
        closedir(d);
    }
    free(copy);
}

static void complete_files(Matches *m, const char *prefix) {
    const char *slash = strrchr(prefix, '/');
    char dirpart[PATH_MAX];
    const char *base;
    const char *display;

    if (slash) {
        size_t dlen = (size_t)(slash - prefix);
        if (dlen == 0)
            snprintf(dirpart, sizeof dirpart, "/");
        else
            snprintf(dirpart, sizeof dirpart, "%.*s", (int)dlen, prefix);
        base = slash + 1;
        display = prefix;
    } else {
        snprintf(dirpart, sizeof dirpart, ".");
        base = prefix;
        display = prefix;
    }

    DIR *d;
    char realdir[PATH_MAX];
    const char *open_dir = dirpart;
    if (dirpart[0] == '~' &&
        (dirpart[1] == '\0' || dirpart[1] == '/')) {
        const char *home = getenv("HOME");
        if (!home)
            return;
        if (dirpart[1] == '\0')
            snprintf(realdir, sizeof realdir, "%s", home);
        else
            snprintf(realdir, sizeof realdir, "%s%s", home, dirpart + 1);
        open_dir = realdir;
    }

    d = opendir(open_dir);
    if (!d)
        return;

    size_t base_len = strlen(base);
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        if (de->d_name[0] == '.' && (base_len == 0 || base[0] != '.'))
            continue;
        if (strncmp(de->d_name, base, base_len) != 0)
            continue;

        char full[PATH_MAX];
        int n = snprintf(full, sizeof full, "%s/%s", open_dir, de->d_name);
        if (n < 0 || (size_t)n >= sizeof full)
            continue;

        char candidate[PATH_MAX];
        if (slash) {
            n = snprintf(candidate, sizeof candidate, "%.*s%s",
                         (int)(base - display), display, de->d_name);
        } else {
            n = snprintf(candidate, sizeof candidate, "%s", de->d_name);
        }
        if (n < 0 || (size_t)n >= sizeof candidate)
            continue;

        struct stat st;
        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
            size_t len = strlen(candidate);
            if (len + 1 < sizeof candidate) {
                candidate[len] = '/';
                candidate[len + 1] = '\0';
            }
        }
        matches_add(m, candidate);
    }
    closedir(d);
}

static size_t common_prefix(const Matches *m) {
    size_t common = strlen(m->v[0]);
    for (size_t i = 1; i < m->n; i++) {
        size_t j = 0;
        while (j < common && m->v[0][j] == m->v[i][j])
            j++;
        common = j;
    }
    return common;
}

static void complete(Editor *e, const char *prompt) {
    int start = e->pos;
    while (start > 0) {
        unsigned char c = (unsigned char)e->buf[start - 1];
        if (isspace(c) || strchr("|;&<>", (int)c))
            break;
        start--;
    }
    while (e->pos < e->len) {
        unsigned char c = (unsigned char)e->buf[e->pos];
        if (isspace(c) || strchr("|;&<>", (int)c))
            break;
        e->pos++;
    }
    size_t plen = (size_t)(e->pos - start);
    if (plen == 0) {
        bell();
        return;
    }

    char *prefix = strndup(e->buf + start, plen);
    if (!prefix)
        return;

    int cmdpos = 1;
    int i = start - 1;
    while (i >= 0 && isspace((unsigned char)e->buf[i]))
        i--;
    if (i < 0 || strchr("|;&", e->buf[i]))
        cmdpos = 1;
    else
        cmdpos = 0;

    Matches m = {0};
    if (cmdpos && strchr(prefix, '/') == NULL)
        complete_commands(&m, prefix, plen);
    else
        complete_files(&m, prefix);
    free(prefix);

    if (m.n == 0) {
        bell();
        matches_free(&m);
        return;
    }

    if (m.n == 1) {
        if (strlen(m.v[0]) > plen)
            editor_insert_str(e, m.v[0] + plen);
        redraw(prompt, e);
        matches_free(&m);
        return;
    }

    size_t common = common_prefix(&m);
    if (common > plen) {
        char *extra = strndup(m.v[0] + plen, common - plen);
        if (extra) {
            editor_insert_str(e, extra);
            free(extra);
        }
        redraw(prompt, e);
        matches_free(&m);
        return;
    }

    out_str(STDOUT_FILENO, "\r\n");
    for (size_t j = 0; j < m.n; j++) {
        out_str(STDOUT_FILENO, m.v[j]);
        out_str(STDOUT_FILENO, (j + 1 < m.n) ? "  " : "");
    }
    out_str(STDOUT_FILENO, "\r\n");
    redraw(prompt, e);
    matches_free(&m);
}

static int read_key(int fd, int *key) {
    unsigned char c;
    for (;;) {
        ssize_t n = read(fd, &c, 1);
        if (n == 1)
            break;
        if (n < 0 && errno == EINTR)
            continue;
        return n < 0 ? -1 : 0;
    }

    if (c != 27) {
        *key = (int)c;
        return 1;
    }

    unsigned char seq[8];
    size_t n = 0;
    while (n < sizeof seq) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 20);
        if (pr <= 0)
            break;
        unsigned char b;
        ssize_t r = read(fd, &b, 1);
        if (r != 1)
            break;
        seq[n++] = b;
        if (seq[0] == 'O')
            break;
        if (seq[0] == '[' && n >= 2) {
            unsigned char last = seq[n - 1];
            if (last >= 0x40 && last <= 0x7e)
                break;
        }
    }

    if (n == 0) {
        *key = 27;
        return 1;
    }

    char s[sizeof seq + 1];
    memcpy(s, seq, n);
    s[n] = '\0';

    if (seq[0] == '[') {
        if (strcmp(s, "[A") == 0)
            *key = KEY_UP;
        else if (strcmp(s, "[B") == 0)
            *key = KEY_DOWN;
        else if (strcmp(s, "[C") == 0)
            *key = KEY_RIGHT;
        else if (strcmp(s, "[D") == 0)
            *key = KEY_LEFT;
        else if (strcmp(s, "[H") == 0 || strcmp(s, "[1~") == 0)
            *key = KEY_HOME;
        else if (strcmp(s, "[F") == 0 || strcmp(s, "[4~") == 0)
            *key = KEY_END;
        else if (strcmp(s, "[3~") == 0)
            *key = KEY_DELETE;
        else
            *key = KEY_IGNORE;
    } else if (seq[0] == 'O' && n >= 2) {
        if (seq[1] == 'A')
            *key = KEY_UP;
        else if (seq[1] == 'B')
            *key = KEY_DOWN;
        else if (seq[1] == 'C')
            *key = KEY_RIGHT;
        else if (seq[1] == 'D')
            *key = KEY_LEFT;
        else if (seq[1] == 'H')
            *key = KEY_HOME;
        else if (seq[1] == 'F')
            *key = KEY_END;
        else
            *key = KEY_IGNORE;
    } else {
        *key = KEY_IGNORE;
    }
    return 1;
}

static char *read_basic(const char *prompt) {
    if (prompt) {
        fputs(prompt, stdout);
        fflush(stdout);
    }
    char *line = NULL;
    size_t cap = 0;
    ssize_t n = getline(&line, &cap, stdin);
    if (n < 0) {
        free(line);
        return NULL;
    }
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        line[--n] = '\0';
    return line;
}

char *line_read(const char *prompt) {
    g_color = (getenv("NO_COLOR") == NULL);

    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO))
        return read_basic(prompt);

    struct termios old;
    struct termios raw;
    if (tcgetattr(STDIN_FILENO, &old) < 0)
        return read_basic(prompt);
    raw = old;
    raw.c_lflag &= (tcflag_t)~(ICANON | ECHO | IEXTEN | ISIG);
    raw.c_iflag &= (tcflag_t)~(IXON | ICRNL | BRKINT | INPCK | ISTRIP);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) < 0)
        return read_basic(prompt);

    Editor e;
    memset(&e, 0, sizeof e);
    e.hist_index = -1;

    out_str(STDOUT_FILENO, prompt);

    int done = 0;
    int eof = 0;
    while (!done) {
        int key;
        int r = read_key(STDIN_FILENO, &key);
        if (r <= 0) {
            if (r == 0 && e.len > 0) {
                if (e.pos < e.len) {
                    delete_at(&e);
                    redraw(prompt, &e);
                } else {
                    bell();
                }
                continue;
            }
            out_str(STDOUT_FILENO, "\r\n");
            eof = 1;
            break;
        }

        if (key != 18) /* Ctrl-R keeps the search alive */
            e.search_active = 0;

        switch (key) {
        case '\r':
        case '\n':
            out_str(STDOUT_FILENO, "\r\n");
            done = 1;
            break;
        case 3: /* Ctrl-C */
            e.len = 0;
            e.pos = 0;
            e.hist_index = -1;
            e.buf[0] = '\0';
            out_str(STDOUT_FILENO, "^C\r\n");
            done = 1;
            break;
        case 4: /* Ctrl-D */
            if (e.len == 0) {
                out_str(STDOUT_FILENO, "\r\n");
                eof = 1;
                done = 1;
            } else if (e.pos < e.len) {
                delete_at(&e);
                redraw(prompt, &e);
            } else {
                bell();
            }
            break;
        case 1: /* Ctrl-A */
            e.pos = 0;
            redraw(prompt, &e);
            break;
        case 5: /* Ctrl-E */
            if (e.pos == e.len && accept_suggestion(&e, prompt))
                break;
            e.pos = e.len;
            redraw(prompt, &e);
            break;
        case 2: /* Ctrl-B */
            if (e.pos > 0) {
                e.pos--;
                redraw(prompt, &e);
            } else {
                bell();
            }
            break;
        case 6: /* Ctrl-F */
            if (e.pos < e.len) {
                e.pos++;
                redraw(prompt, &e);
            } else if (!accept_suggestion(&e, prompt)) {
                bell();
            }
            break;
        case 11: /* Ctrl-K */
            kill_to_end(&e);
            redraw(prompt, &e);
            break;
        case 12: /* Ctrl-L */
            out_str(STDOUT_FILENO, "\033[2J\033[H");
            redraw(prompt, &e);
            break;
        case 14: /* Ctrl-N */
            hist_next(&e);
            redraw(prompt, &e);
            break;
        case 16: /* Ctrl-P */
            hist_prev(&e);
            redraw(prompt, &e);
            break;
        case 18: { /* Ctrl-R: reverse history search */
            if (!e.search_active) {
                e.search_active = 1;
                e.search_match = g_hist_len;
                int n = e.len;
                if (n >= EDIT_MAX)
                    n = EDIT_MAX - 1;
                memcpy(e.search_query, e.buf, (size_t)n);
                e.search_query[n] = '\0';
                e.hist_index = -1;
            }

            int found = -1;
            for (int i = e.search_match - 1; i >= 0; i--) {
                if (e.search_query[0] == '\0' ||
                    strstr(g_hist[i], e.search_query) != NULL) {
                    found = i;
                    break;
                }
            }
            if (found < 0) {
                bell();
            } else {
                e.search_match = found;
                editor_set(&e, g_hist[found]);
                redraw(prompt, &e);
            }
            break;
        }
        case 21: /* Ctrl-U */
            kill_to_start(&e);
            redraw(prompt, &e);
            break;
        case 23: /* Ctrl-W */
            kill_word(&e);
            redraw(prompt, &e);
            break;
        case 26: /* Ctrl-Z: no job control */
            bell();
            break;
        case 127:
        case 8:
            delete_before(&e);
            redraw(prompt, &e);
            break;
        case '\t':
            complete(&e, prompt);
            break;
        case KEY_LEFT:
            if (e.pos > 0) {
                e.pos--;
                redraw(prompt, &e);
            } else {
                bell();
            }
            break;
        case KEY_RIGHT:
            if (e.pos < e.len) {
                e.pos++;
                redraw(prompt, &e);
            } else if (!accept_suggestion(&e, prompt)) {
                bell();
            }
            break;
        case KEY_UP:
            hist_prev(&e);
            redraw(prompt, &e);
            break;
        case KEY_DOWN:
            hist_next(&e);
            redraw(prompt, &e);
            break;
        case KEY_HOME:
            e.pos = 0;
            redraw(prompt, &e);
            break;
        case KEY_END:
            if (e.pos == e.len && accept_suggestion(&e, prompt))
                break;
            e.pos = e.len;
            redraw(prompt, &e);
            break;
        case KEY_DELETE:
            delete_at(&e);
            redraw(prompt, &e);
            break;
        default:
            if (key >= 32 && key < 127) {
                if (editor_insert(&e, (char)key) < 0)
                    bell();
                redraw(prompt, &e);
            } else if (key != KEY_IGNORE) {
                bell();
            }
            break;
        }
    }

    if (tcsetattr(STDIN_FILENO, TCSANOW, &old) < 0) {
        /* keep going; the shell still works */
    }
    if (eof)
        return NULL;
    return strdup(e.buf);
}
