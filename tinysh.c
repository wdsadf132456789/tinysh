#include <errno.h>
#include <limits.h>
#include <pwd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "line.h"
#include "tinysh.h"

static void prompt_add(char *out, size_t cap, size_t *len, const char *s) {
    size_t n = strlen(s);
    if (*len + n >= cap)
        n = cap - 1 - *len;
    if (n == 0)
        return;
    memcpy(out + *len, s, n);
    *len += n;
    out[*len] = '\0';
}

static void prompt_addc(char *out, size_t cap, size_t *len, char c) {
    if (*len + 1 >= cap)
        return;
    out[(*len)++] = c;
    out[*len] = '\0';
}

static void add_cwd(char *out, size_t cap, size_t *len, int full) {
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof cwd)) {
        prompt_add(out, cap, len, "?");
        return;
    }

    const char *home = getenv("HOME");
    if (home && *home) {
        size_t n = strlen(home);
        if (strncmp(cwd, home, n) == 0 &&
            (cwd[n] == '\0' || cwd[n] == '/')) {
            if (!full) {
                if (cwd[n] == '\0')
                    prompt_add(out, cap, len, "~");
                else
                    prompt_add(out, cap, len, cwd + n + 1);
                return;
            }
            prompt_add(out, cap, len, "~");
            prompt_add(out, cap, len, cwd + n);
            return;
        }
    }
    if (!full) {
        const char *slash = strrchr(cwd, '/');
        if (slash && slash[1] != '\0') {
            prompt_add(out, cap, len, slash + 1);
            return;
        }
        if (slash == cwd) {
            prompt_add(out, cap, len, "/");
            return;
        }
    }
    prompt_add(out, cap, len, cwd);
}

static const char *default_ps1(void) {
    if (isatty(STDOUT_FILENO) && !getenv("NO_COLOR"))
        return "\\[\\033[1;34m\\]\\w\\[\\033[0m\\] \\$ ";
    return "\\w \\$ ";
}

static const char *default_ps2(void) {
    return "> ";
}

static char *render_prompt(const char *fmt) {
    char out[4096];
    size_t len = 0;
    out[0] = '\0';

    const char *user = "?";
    struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_name)
        user = pw->pw_name;

    char host[256] = "";
    if (gethostname(host, sizeof host) != 0)
        host[0] = '\0';
    host[sizeof host - 1] = '\0';

    for (const char *p = fmt; *p; p++) {
        if (*p != '\\') {
            prompt_addc(out, sizeof out, &len, *p);
            continue;
        }
        p++;
        if (!*p) {
            prompt_addc(out, sizeof out, &len, '\\');
            break;
        }

        if (*p >= '0' && *p <= '7') {
            int val = 0;
            int count = 0;
            while (count < 3 && *p >= '0' && *p <= '7') {
                val = val * 8 + (*p - '0');
                p++;
                count++;
            }
            p--;
            prompt_addc(out, sizeof out, &len, (char)val);
            continue;
        }

        switch (*p) {
        case 'w':
            add_cwd(out, sizeof out, &len, 1);
            break;
        case 'W':
            add_cwd(out, sizeof out, &len, 0);
            break;
        case 'u':
            prompt_add(out, sizeof out, &len, user);
            break;
        case 'h': {
            char short_host[256];
            snprintf(short_host, sizeof short_host, "%s", host);
            char *dot = strchr(short_host, '.');
            if (dot)
                *dot = '\0';
            prompt_add(out, sizeof out, &len, short_host);
            break;
        }
        case 'H':
            prompt_add(out, sizeof out, &len, host);
            break;
        case '$':
            prompt_addc(out, sizeof out, &len, geteuid() == 0 ? '#' : '$');
            break;
        case 'n':
            prompt_addc(out, sizeof out, &len, '\n');
            break;
        case 't': {
            time_t now = time(NULL);
            struct tm tm;
            if (localtime_r(&now, &tm)) {
                char buf[16];
                if (strftime(buf, sizeof buf, "%H:%M:%S", &tm))
                    prompt_add(out, sizeof out, &len, buf);
            }
            break;
        }
        case 'd': {
            time_t now = time(NULL);
            struct tm tm;
            if (localtime_r(&now, &tm)) {
                char buf[32];
                if (strftime(buf, sizeof buf, "%a %b %d", &tm))
                    prompt_add(out, sizeof out, &len, buf);
            }
            break;
        }
        case '!': {
            char buf[32];
            snprintf(buf, sizeof buf, "%d", line_history_count() + 1);
            prompt_add(out, sizeof out, &len, buf);
            break;
        }
        case 's':
            prompt_add(out, sizeof out, &len, "tinysh");
            break;
        case 'e':
            prompt_addc(out, sizeof out, &len, '\033');
            break;
        case '\\':
            prompt_addc(out, sizeof out, &len, '\\');
            break;
        case '[':
        case ']':
            break; /* readline-style non-printing markers */
        default:
            prompt_addc(out, sizeof out, &len, *p);
            break;
        }
    }

    return strdup(out);
}

static char *make_prompt(void) {
    const char *ps1 = getenv("PS1");
    if (!ps1 || !*ps1)
        ps1 = default_ps1();
    return render_prompt(ps1);
}

static char *make_ps2_prompt(void) {
    const char *ps2 = getenv("PS2");
    if (!ps2 || !*ps2)
        ps2 = default_ps2();
    return render_prompt(ps2);
}

static char *history_path(void) {
    const char *env = getenv("TINYSH_HISTORY");
    if (env && *env)
        return strdup(env);
    const char *home = getenv("HOME");
    if (!home || !*home)
        return NULL;
    size_t n = strlen(home) + sizeof "/.tinysh_history";
    char *path = malloc(n);
    if (!path)
        return NULL;
    snprintf(path, n, "%s/.tinysh_history", home);
    return path;
}

static int validate_line(const char *line) {
    ParseState ps;
    parse_init(&ps, line);

    Pipeline p;
    int r;
    while ((r = parse_next(&ps, &p)) > 0)
        free_pipeline(&p);
    return r;
}

int run_commands(const char *line, int prevalidate) {
    if (prevalidate && validate_line(line) < 0) {
        g_last_status = 2;
        return 2;
    }

    ParseState ps;
    parse_init(&ps, line);

    Pipeline original;
    int status = g_last_status;
    int run = 1;

    while (*ps.cursor) {
        const char *start = ps.cursor;
        int r = parse_next(&ps, &original);
        if (r < 0) {
            status = 2;
            g_last_status = 2;
            break;
        }
        if (r == 0)
            break;

        size_t n = (size_t)(ps.cursor - start);
        char *seg = strndup(start, n);
        char *expanded = seg ? expand_aliases(seg) : NULL;
        free(seg);
        if (!expanded) {
            free_pipeline(&original);
            status = 1;
            g_last_status = 1;
            break;
        }

        ParseState ps2;
        parse_init(&ps2, expanded);
        Pipeline p;
        int r2 = parse_next(&ps2, &p);
        if (r2 < 0) {
            status = 2;
            g_last_status = 2;
        } else if (r2 > 0) {
            if (run) {
                status = run_pipeline(p.cmds, p.ncmds, p.background);
                g_last_status = status;
            }
            int sep = p.sep;
            free_pipeline(&p);

            if (sep == SEP_AND)
                run = (status == 0);
            else if (sep == SEP_OR)
                run = (status != 0);
            else
                run = 1;
        }
        free_pipeline(&original);
        free(expanded);
        if (g_exit_requested || g_return_requested || r2 < 0)
            break;
    }

    g_last_status = status;
    return status;
}

char *capture_command(const char *cmd) {
    int pipefd[2];
    if (pipe(pipefd) < 0)
        return NULL;

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return NULL;
    }
    if (pid == 0) {
        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0)
            _exit(126);
        close(pipefd[1]);
        g_exit_requested = 0;
        g_return_requested = 0;
        run_commands(cmd, 0);
        fflush(stdout);
        _exit(g_last_status & 255);
    }

    close(pipefd[1]);

    size_t cap = 4096;
    size_t len = 0;
    char *buf = malloc(cap);
    if (!buf) {
        close(pipefd[0]);
        int st;
        waitpid(pid, &st, 0);
        return NULL;
    }

    for (;;) {
        if (len + 1 >= cap) {
            if (cap > SIZE_MAX / 2) {
                free(buf);
                close(pipefd[0]);
                int st;
                waitpid(pid, &st, 0);
                return NULL;
            }
            size_t ncap = cap * 2;
            char *tmp = realloc(buf, ncap);
            if (!tmp) {
                free(buf);
                close(pipefd[0]);
                int st;
                waitpid(pid, &st, 0);
                return NULL;
            }
            buf = tmp;
            cap = ncap;
        }
        ssize_t n = read(pipefd[0], buf + len, cap - len - 1);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            free(buf);
            close(pipefd[0]);
            int st;
            waitpid(pid, &st, 0);
            return NULL;
        }
        if (n == 0)
            break;
        len += (size_t)n;
    }
    close(pipefd[0]);

    int st;
    waitpid(pid, &st, 0);

    while (len > 0 && buf[len - 1] == '\n')
        buf[--len] = '\0';
    buf[len] = '\0';
    return buf;
}

static int run_line(const char *line) {
    return run_commands(line, 1);
}

static char *read_all(FILE *f) {
    char *buf = NULL;
    size_t len = 0;
    size_t cap = 0;
    char *line = NULL;
    size_t linecap = 0;
    ssize_t n;

    while ((n = getline(&line, &linecap, f)) >= 0) {
        size_t need = len + (size_t)n + 1;
        if (need > cap) {
            size_t ncap = cap ? cap : 4096;
            while (ncap < need) {
                if (ncap > SIZE_MAX / 2) {
                    free(line);
                    free(buf);
                    return NULL;
                }
                ncap *= 2;
            }
            char *tmp = realloc(buf, ncap);
            if (!tmp) {
                free(line);
                free(buf);
                return NULL;
            }
            buf = tmp;
            cap = ncap;
        }
        memcpy(buf + len, line, (size_t)n);
        len += (size_t)n;
        buf[len] = '\0';
    }
    free(line);
    return buf;
}

static int run_file(const char *path) {
    FILE *f = NULL;
    if (strcmp(path, "-") == 0) {
        f = stdin;
    } else {
        f = fopen(path, "r");
        if (!f) {
            fprintf(stderr, "tinysh: %s: %s\n", path, strerror(errno));
            return 1;
        }
    }

    char *text = read_all(f);
    if (f != stdin)
        fclose(f);
    if (!text)
        return g_last_status;

    int status = run_commands(text, 0);
    free(text);
    return status;
}

static int ends_with_line_continuation(const char *s) {
    size_t len = strlen(s);
    size_t bs = 0;
    while (bs < len && s[len - 1 - bs] == '\\')
        bs++;
    return (bs % 2) == 1;
}

static char *read_interactive_line(void) {
    char *prompt = make_prompt();
    if (!prompt)
        prompt = strdup("tinysh> ");
    char *line = line_read(prompt ? prompt : "tinysh> ");
    free(prompt);
    if (!line)
        return NULL;

    size_t cap = strlen(line) + 1;
    size_t len = strlen(line);
    char *buf = line;

    while (ends_with_line_continuation(buf)) {
        char *ps2 = make_ps2_prompt();
        char *more = line_read(ps2 ? ps2 : "> ");
        free(ps2);
        if (!more)
            break;
        size_t more_len = strlen(more);
        size_t need = len + 1 + more_len + 1;
        if (need > cap) {
            size_t ncap = cap ? cap * 2 : 64;
            while (ncap < need)
                ncap *= 2;
            char *tmp = realloc(buf, ncap);
            if (!tmp) {
                free(more);
                return buf;
            }
            buf = tmp;
            cap = ncap;
        }
        buf[len++] = '\n';
        memcpy(buf + len, more, more_len + 1);
        len += more_len;
        free(more);
    }

    return buf;
}

static int repl(void) {
    g_interactive = 1;
    char *hist = history_path();
    line_history_load(hist);
    alias_load();

    for (;;) {
        char *line = read_interactive_line();
        if (!line)
            break;
        if (*line) {
            line_history_add(line);
            state_auto_checkpoint(line);
            run_line(line);
        }
        free(line);
        if (g_exit_requested)
            break;
    }

    line_history_save(hist);
    free(hist);
    return g_last_status;
}

static void usage(void) {
    puts("usage: tinysh [-c command] [script]");
    puts("       tinysh --help | --version");
    puts("");
    puts("Options:");
    puts("  -c command   Execute a command string and exit");
    puts("  --help       Show this help and exit");
    puts("  --version    Show version and exit");
    puts("");
    puts("A small bash-flavoured shell. Run 'help' inside tinysh for syntax.");
}

static void init_pwd(void) {
    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof cwd))
        setenv("PWD", cwd, 1);
}

int main(int argc, char **argv) {
    shell_signals();
    init_pwd();

    const char *command = NULL;
    const char *script = NULL;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "-c") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "tinysh: -c: option requires an argument\n");
                return 2;
            }
            command = argv[++i];
            break;
        }
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            usage();
            return 0;
        }
        if (strcmp(arg, "--version") == 0) {
            puts("tinysh " TINYSH_VERSION);
            return 0;
        }
        if (strcmp(arg, "--") == 0) {
            i++;
            if (i < argc)
                script = argv[i];
            break;
        }
        if (arg[0] == '-' && arg[1] != '\0') {
            fprintf(stderr, "tinysh: %s: unknown option\n", arg);
            return 2;
        }
        script = arg;
        break;
    }

    if (command)
        return run_line(command) & 255;

    if (script)
        return run_file(script) & 255;

    if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO))
        return repl() & 255;

    return run_file("-") & 255;
}
