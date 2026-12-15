#include <ctype.h>
#include <errno.h>
#include <glob.h>
#include <limits.h>
#include <pwd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "tinysh.h"

typedef enum {
    TOK_EOF = 0,
    TOK_WORD,
    TOK_PIPE,
    TOK_AND,
    TOK_OR,
    TOK_SEP,
    TOK_AMP,
    TOK_REDIR,
    TOK_NEWLINE
} TokType;

typedef struct {
    TokType type;
    char *text;
    int quoted;
    RedirKind kind;
    int fd;
    int dup_fd;
    int append;
} Token;

typedef struct {
    const char *p;
    int failed;
} Scanner;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buf;

static int fail(Scanner *sc, const char *msg) {
    if (!sc->failed)
        fprintf(stderr, "tinysh: syntax error: %s\n", msg);
    sc->failed = 1;
    return -1;
}

static int buf_reserve(Buf *b, size_t extra) {
    if (extra > SIZE_MAX - b->len - 1)
        return -1;
    size_t need = b->len + extra + 1;
    if (need <= b->cap)
        return 0;
    size_t cap = b->cap ? b->cap : 32;
    while (cap < need) {
        if (cap > SIZE_MAX / 2)
            return -1;
        cap *= 2;
    }
    char *p = realloc(b->data, cap);
    if (!p)
        return -1;
    b->data = p;
    b->cap = cap;
    return 0;
}

static int buf_addc(Buf *b, char c) {
    if (buf_reserve(b, 1) < 0)
        return -1;
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
    return 0;
}

static int buf_addmem(Buf *b, const char *s, size_t n) {
    if (buf_reserve(b, n) < 0)
        return -1;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static char *buf_take(Buf *b) {
    if (!b->data) {
        b->data = malloc(1);
        if (!b->data)
            return NULL;
        b->data[0] = '\0';
        b->cap = 1;
        b->len = 0;
    }
    return b->data;
}

static int is_delim(unsigned char c) {
    return c == '|' || c == '&' || c == ';' || c == '<' || c == '>' ||
           isspace(c) != 0;
}

static int is_name_start(unsigned char c) {
    return isalpha(c) != 0 || c == '_';
}

static int is_name_char(unsigned char c) {
    return isalnum(c) != 0 || c == '_';
}

static int append_env(Buf *b, const char *name, size_t n) {
    char key[128];
    if (n >= sizeof key)
        return 0;
    memcpy(key, name, n);
    key[n] = '\0';
    const char *v = getenv(key);
    if (v && buf_addmem(b, v, strlen(v)) < 0)
        return -1;
    return 0;
}

static int append_status(Buf *b) {
    char tmp[32];
    int n = snprintf(tmp, sizeof tmp, "%d", g_last_status);
    if (n < 0)
        return -1;
    return buf_addmem(b, tmp, (size_t)n);
}

static int append_pid(Buf *b) {
    char tmp[32];
    int n = snprintf(tmp, sizeof tmp, "%ld", (long)getpid());
    if (n < 0)
        return -1;
    return buf_addmem(b, tmp, (size_t)n);
}

static int append_bgpid(Buf *b) {
    char tmp[32];
    int n = snprintf(tmp, sizeof tmp, "%ld", g_last_bg_pid);
    if (n < 0)
        return -1;
    return buf_addmem(b, tmp, (size_t)n);
}

/* p points at the '(' after '$'; return the matching ')' or NULL. */
static const char *find_subst_end(const char *p) {
    int depth = 1;
    char quote = 0;
    p++;
    for (; *p; p++) {
        if (quote) {
            if (quote == '"' && *p == '\\' && p[1]) {
                p++;
                continue;
            }
            if (*p == quote)
                quote = 0;
            continue;
        }
        if (*p == '\'' || *p == '"') {
            quote = *p;
            continue;
        }
        if (*p == '\\' && p[1]) {
            p++;
            continue;
        }
        if (*p == '$' && p[1] == '(') {
            depth++;
            p++;
            continue;
        }
        if (*p == ')') {
            if (--depth == 0)
                return p;
            continue;
        }
    }
    return NULL;
}

static int expand_dollar(Scanner *sc, Buf *b) {
    const char *p = sc->p + 1;
    if (*p == '(') {
        const char *cmdstart = p + 1;
        const char *end = find_subst_end(p);
        if (!end)
            return fail(sc, "unterminated command substitution");
        size_t n = (size_t)(end - cmdstart);
        char *cmd = malloc(n + 1);
        if (!cmd)
            return -1;
        memcpy(cmd, cmdstart, n);
        cmd[n] = '\0';
        char *out = capture_command(cmd);
        free(cmd);
        if (!out)
            return -1;
        int rc = buf_addmem(b, out, strlen(out));
        free(out);
        sc->p = end + 1;
        return rc;
    }
    if (*p == '{') {
        p++;
        const char *start = p;
        while (*p && *p != '}')
            p++;
        if (!*p)
            return fail(sc, "missing '}' in variable expansion");
        size_t n = (size_t)(p - start);
        p++;
        sc->p = p;
        if (n == 1 && start[0] == '?')
            return append_status(b);
        if (n == 1 && start[0] == '$')
            return append_pid(b);
        if (n == 1 && start[0] == '!')
            return append_bgpid(b);
        return append_env(b, start, n);
    }
    if (*p == '?') {
        sc->p = p + 1;
        return append_status(b);
    }
    if (*p == '$') {
        sc->p = p + 1;
        return append_pid(b);
    }
    if (*p == '!') {
        sc->p = p + 1;
        return append_bgpid(b);
    }
    if (is_name_start((unsigned char)*p)) {
        const char *start = p;
        while (is_name_char((unsigned char)*p))
            p++;
        size_t n = (size_t)(p - start);
        sc->p = p;
        return append_env(b, start, n);
    }
    sc->p = p;
    return buf_addc(b, '$');
}

static int expand_tilde(Scanner *sc, Buf *b) {
    const char *p = sc->p + 1;
    if (*p == '\0' || *p == '/' || is_delim((unsigned char)*p)) {
        const char *home = getenv("HOME");
        if (!home) {
            struct passwd *pw = getpwuid(getuid());
            home = pw ? pw->pw_dir : NULL;
        }
        if (home && buf_addmem(b, home, strlen(home)) < 0)
            return -1;
        sc->p = p;
        return 0;
    }

    const char *start = p;
    while (*p && *p != '/' && !is_delim((unsigned char)*p))
        p++;
    size_t n = (size_t)(p - start);
    if (n > 0 && n < 256) {
        char name[256];
        memcpy(name, start, n);
        name[n] = '\0';
        struct passwd *pw = getpwnam(name);
        if (pw) {
            if (buf_addmem(b, pw->pw_dir, strlen(pw->pw_dir)) < 0)
                return -1;
            sc->p = p;
            return 0;
        }
    }
    sc->p = start;
    return buf_addc(b, '~');
}

static int scan_word(Scanner *sc, Token *tok) {
    Buf b = {0};
    int quoted = 0;

    tok->text = NULL;
    tok->quoted = 0;
    tok->type = TOK_WORD;

    if (*sc->p == '~') {
        if (expand_tilde(sc, &b) < 0) {
            free(b.data);
            return -1;
        }
    }

    for (;;) {
        unsigned char c = (unsigned char)*sc->p;
        if (c == '\0' || is_delim(c))
            break;

        if (c == '\'') {
            quoted = 1;
            sc->p++;
            while (*sc->p && *sc->p != '\'') {
                if (buf_addc(&b, *sc->p++) < 0) {
                    free(b.data);
                    return -1;
                }
            }
            if (*sc->p != '\'') {
                free(b.data);
                return fail(sc, "unterminated single quote");
            }
            sc->p++;
            continue;
        }

        if (c == '"') {
            quoted = 1;
            sc->p++;
            while (*sc->p && *sc->p != '"') {
                if (*sc->p == '\\') {
                    sc->p++;
                    if (!*sc->p) {
                        free(b.data);
                        return fail(sc, "unterminated double quote");
                    }
                    if (*sc->p == '\n') {
                        sc->p++;
                        continue;
                    }
                    if (*sc->p == '\r' && sc->p[1] == '\n') {
                        sc->p += 2;
                        continue;
                    }
                    char e = *sc->p;
                    if (e == '$' || e == '`' || e == '"' || e == '\\') {
                        if (buf_addc(&b, e) < 0) {
                            free(b.data);
                            return -1;
                        }
                        sc->p++;
                    } else {
                        if (buf_addc(&b, '\\') < 0) {
                            free(b.data);
                            return -1;
                        }
                    }
                    continue;
                }
                if (*sc->p == '$') {
                    if (expand_dollar(sc, &b) < 0) {
                        free(b.data);
                        return -1;
                    }
                    continue;
                }
                if (buf_addc(&b, *sc->p++) < 0) {
                    free(b.data);
                    return -1;
                }
            }
            if (*sc->p != '"') {
                free(b.data);
                return fail(sc, "unterminated double quote");
            }
            sc->p++;
            continue;
        }

        if (c == '\\') {
            quoted = 1;
            sc->p++;
            if (*sc->p == '\n') {
                sc->p++;
                continue;
            }
            if (*sc->p == '\r' && sc->p[1] == '\n') {
                sc->p += 2;
                continue;
            }
            if (!*sc->p) {
                if (buf_addc(&b, '\\') < 0) {
                    free(b.data);
                    return -1;
                }
                break;
            }
            if (buf_addc(&b, *sc->p++) < 0) {
                free(b.data);
                return -1;
            }
            continue;
        }

        if (c == '$') {
            if (expand_dollar(sc, &b) < 0) {
                free(b.data);
                return -1;
            }
            continue;
        }

        if (buf_addc(&b, (char)c) < 0) {
            free(b.data);
            return -1;
        }
        sc->p++;
    }

    tok->text = buf_take(&b);
    if (!tok->text) {
        free(b.data);
        return -1;
    }
    tok->quoted = quoted;
    return 0;
}

/* Returns 1 if a redirection was scanned, 0 if this is an ordinary word,
   -1 on syntax error. */
static int scan_redirect(Scanner *sc, Token *tok) {
    const char *p = sc->p;
    int fd = -1;

    if (isdigit((unsigned char)*p)) {
        long v = 0;
        const char *q = p;
        while (isdigit((unsigned char)*q)) {
            if (v > (INT_MAX - 9) / 10)
                return 0;
            v = v * 10 + (*q - '0');
            q++;
        }
        if (*q != '<' && *q != '>')
            return 0;
        fd = (int)v;
        p = q;
    }

    if (*p == '<') {
        if (p[1] == '<')
            return fail(sc, "here-documents are not supported");
        if (p[1] == '&') {
            p += 2;
            tok->kind = REDIR_DUP;
            tok->fd = fd < 0 ? 0 : fd;
            tok->dup_fd = -1;
            tok->append = 0;
            if (isdigit((unsigned char)*p)) {
                long v = 0;
                while (isdigit((unsigned char)*p)) {
                    if (v > (INT_MAX - 9) / 10)
                        return fail(sc, "bad file descriptor");
                    v = v * 10 + (*p - '0');
                    p++;
                }
                tok->dup_fd = (int)v;
            }
            sc->p = p;
            tok->type = TOK_REDIR;
            return 1;
        }
        p++;
        tok->kind = REDIR_IN;
        tok->fd = fd < 0 ? 0 : fd;
        tok->dup_fd = -1;
        tok->append = 0;
        sc->p = p;
        tok->type = TOK_REDIR;
        return 1;
    }

    if (*p == '>') {
        if (p[1] == '&') {
            p += 2;
            tok->kind = REDIR_DUP;
            tok->fd = fd < 0 ? 1 : fd;
            tok->dup_fd = -1;
            tok->append = 0;
            if (isdigit((unsigned char)*p)) {
                long v = 0;
                while (isdigit((unsigned char)*p)) {
                    if (v > (INT_MAX - 9) / 10)
                        return fail(sc, "bad file descriptor");
                    v = v * 10 + (*p - '0');
                    p++;
                }
                tok->dup_fd = (int)v;
            }
            sc->p = p;
            tok->type = TOK_REDIR;
            return 1;
        }
        int append = (p[1] == '>');
        if (p[1] == '>' || p[1] == '|')
            p += 2;
        else
            p += 1;
        tok->kind = REDIR_OUT;
        tok->fd = fd < 0 ? 1 : fd;
        tok->dup_fd = -1;
        tok->append = append;
        sc->p = p;
        tok->type = TOK_REDIR;
        return 1;
    }

    return 0;
}

static int next_token(Scanner *sc, Token *tok) {
    memset(tok, 0, sizeof *tok);
    tok->dup_fd = -1;

    const char *p = sc->p;
    for (;;) {
        if (*p == '\0') {
            sc->p = p;
            tok->type = TOK_EOF;
            return 1;
        }
        if (*p == '\\' && p[1] == '\n') {
            p += 2;
            continue;
        }
        if (*p == '\\' && p[1] == '\r' && p[2] == '\n') {
            p += 3;
            continue;
        }
        if (*p == '#') {
            while (*p && *p != '\n')
                p++;
            continue;
        }
        if (*p == '\n') {
            sc->p = p + 1;
            tok->type = TOK_NEWLINE;
            return 1;
        }
        if (*p == '\r') {
            p++;
            continue;
        }
        if (!isspace((unsigned char)*p))
            break;
        p++;
    }
    sc->p = p;

    char c = *p;
    if (c == '|') {
        if (p[1] == '|') {
            sc->p = p + 2;
            tok->type = TOK_OR;
        } else {
            sc->p = p + 1;
            tok->type = TOK_PIPE;
        }
        return 1;
    }

    if (c == '&') {
        if (p[1] == '&') {
            sc->p = p + 2;
            tok->type = TOK_AND;
            return 1;
        }
        if (p[1] == '>') {
            const char *q = p + 2;
            int append = (*q == '>');
            if (append)
                q++;
            tok->type = TOK_REDIR;
            tok->kind = REDIR_OUT;
            tok->fd = -1;
            tok->dup_fd = -1;
            tok->append = append;
            sc->p = q;
            return 1;
        }
        sc->p = p + 1;
        tok->type = TOK_AMP;
        return 1;
    }

    if (c == ';') {
        sc->p = p + 1;
        tok->type = TOK_SEP;
        return 1;
    }

    if (c == '<' || c == '>' || isdigit((unsigned char)c)) {
        int r = scan_redirect(sc, tok);
        if (r != 0)
            return r;
    }

    return scan_word(sc, tok);
}

static void free_command(Command *c) {
    for (int i = 0; i < MAX_ARGS; i++)
        free(c->argv[i]);
    for (int i = 0; i < c->nredirs; i++)
        free(c->redirs[i].file);
    memset(c, 0, sizeof *c);
}

void free_pipeline(Pipeline *p) {
    for (int i = 0; i < p->ncmds; i++)
        free_command(&p->cmds[i]);
    memset(p, 0, sizeof *p);
}

static Command *current_command(Pipeline *p) {
    if (p->ncmds == 0) {
        memset(&p->cmds[0], 0, sizeof p->cmds[0]);
        p->ncmds = 1;
    }
    return &p->cmds[p->ncmds - 1];
}

static int command_empty(const Command *c) {
    return c->argv[0] == NULL && c->nredirs == 0;
}

static int append_field(Command *c, char *word, int do_glob) {
    if (c->argc >= MAX_ARGS - 1)
        return -1;

    if (do_glob && strpbrk(word, "*?[") != NULL) {
        glob_t g = {0};
        int rc = glob(word, 0, NULL, &g);
        if (rc == 0 && g.gl_pathc > 0) {
            for (size_t i = 0; i < g.gl_pathc; i++) {
                if (c->argc >= MAX_ARGS - 1) {
                    globfree(&g);
                    return -1;
                }
                char *dup = strdup(g.gl_pathv[i]);
                if (!dup) {
                    globfree(&g);
                    return -1;
                }
                c->argv[c->argc++] = dup;
            }
            globfree(&g);
            free(word);
            return 0;
        }
        if (rc == GLOB_NOSPACE) {
            globfree(&g);
            return -1;
        }
        globfree(&g);
    }

    c->argv[c->argc++] = word;
    return 0;
}

/* Takes ownership of word (frees it, even on failure). */
static int append_arg(Command *c, char *word, int quoted) {
    if (quoted) {
        int r = append_field(c, word, 0);
        if (r < 0)
            free(word);
        return r;
    }

    const char *p = word;
    int failed = 0;
    while (*p) {
        while (*p && isspace((unsigned char)*p))
            p++;
        if (!*p)
            break;
        const char *start = p;
        while (*p && !isspace((unsigned char)*p))
            p++;
        char *field = strndup(start, (size_t)(p - start));
        if (!field) {
            failed = 1;
            break;
        }
        if (append_field(c, field, 1) < 0) {
            free(field);
            failed = 1;
            break;
        }
    }
    free(word);
    return failed ? -1 : 0;
}

static int add_redirect(Scanner *sc, Pipeline *p, const Token *rt) {
    Command *c = current_command(p);
    Redirect r;
    memset(&r, 0, sizeof r);
    r.kind = rt->kind;
    r.fd = rt->fd;
    r.dup_fd = rt->dup_fd;
    r.append = rt->append;

    if (r.kind == REDIR_DUP && r.dup_fd >= 0) {
        /* 2>&1 style: the target descriptor was part of the operator. */
    } else {
        Token target;
        memset(&target, 0, sizeof target);
        if (next_token(sc, &target) < 0)
            return -1;
        if (target.type != TOK_WORD) {
            free(target.text);
            return fail(sc, "expected target after redirection");
        }

        if (r.kind == REDIR_DUP) {
            char *end = NULL;
            errno = 0;
            long v = strtol(target.text, &end, 10);
            if (errno != 0 || end == target.text || *end != '\0' ||
                v < 0 || v > INT_MAX) {
                free(target.text);
                return fail(sc, "bad file descriptor");
            }
            r.dup_fd = (int)v;
            free(target.text);
        } else {
            r.file = target.text;
        }
    }

    if (c->nredirs >= MAX_REDIRS) {
        free(r.file);
        return fail(sc, "too many redirections");
    }
    c->redirs[c->nredirs++] = r;
    return 0;
}

void parse_init(ParseState *ps, const char *line) {
    ps->cursor = line;
    ps->last_sep = SEP_END;
}

int parse_next(ParseState *ps, Pipeline *out) {
    Scanner sc;
    sc.p = ps->cursor;
    sc.failed = 0;

    Pipeline p;
    memset(&p, 0, sizeof p);

    for (;;) {
        Token tok;
        int r = next_token(&sc, &tok);
        if (r < 0)
            goto error;

        if (tok.type == TOK_EOF) {
            free(tok.text);
            if (p.ncmds > 0) {
                if (command_empty(&p.cmds[p.ncmds - 1])) {
                    fail(&sc, "unexpected end of line");
                    goto error;
                }
                p.sep = SEP_END;
                p.background = 0;
                *out = p;
                ps->cursor = sc.p;
                ps->last_sep = SEP_END;
                return 1;
            }
            if (ps->last_sep == SEP_AND || ps->last_sep == SEP_OR) {
                fail(&sc, "unexpected end of line");
                goto error;
            }
            ps->cursor = sc.p;
            return 0;
        }

        if (tok.type == TOK_WORD) {
            Command *c = current_command(&p);
            if (append_arg(c, tok.text, tok.quoted) < 0) {
                fail(&sc, "too many arguments");
                goto error;
            }
            continue;
        }

        if (tok.type == TOK_REDIR) {
            if (add_redirect(&sc, &p, &tok) < 0)
                goto error;
            continue;
        }

        if (tok.type == TOK_NEWLINE) {
            if (p.ncmds == 0)
                continue;
            if (command_empty(&p.cmds[p.ncmds - 1]))
                continue;
            p.background = 0;
            p.sep = SEP_SEQ;
            *out = p;
            ps->cursor = sc.p;
            ps->last_sep = p.sep;
            return 1;
        }

        if (tok.type == TOK_PIPE) {
            if (p.ncmds == 0 || command_empty(&p.cmds[p.ncmds - 1])) {
                fail(&sc, "unexpected '|'");
                goto error;
            }
            if (p.ncmds >= MAX_CMDS) {
                fail(&sc, "too many commands in pipeline");
                goto error;
            }
            memset(&p.cmds[p.ncmds], 0, sizeof p.cmds[p.ncmds]);
            p.ncmds++;
            continue;
        }

        /* TOK_SEP, TOK_AMP, TOK_AND, TOK_OR */
        if (p.ncmds == 0 || command_empty(&p.cmds[p.ncmds - 1])) {
            fail(&sc, "unexpected separator");
            goto error;
        }
        p.background = (tok.type == TOK_AMP);
        if (tok.type == TOK_AND)
            p.sep = SEP_AND;
        else if (tok.type == TOK_OR)
            p.sep = SEP_OR;
        else
            p.sep = SEP_SEQ;
        *out = p;
        ps->cursor = sc.p;
        ps->last_sep = p.sep;
        return 1;
    }

error:
    free_pipeline(&p);
    ps->cursor = sc.p;
    return -1;
}
