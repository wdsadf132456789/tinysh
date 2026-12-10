#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tinysh.h"

static char *expand_vars(const char *s) {
    char *out = malloc(2048);
    if (!out) return NULL;
    size_t j = 0;
    for (size_t i = 0; s[i] && j < 2046; ) {
        if (s[i] == '$' && (isalnum((unsigned char)s[i + 1]) || s[i + 1] == '_')) {
            char k[128];
            size_t kl = 0;
            i++;
            while (s[i] && (isalnum((unsigned char)s[i]) || s[i] == '_') && kl < 127)
                k[kl++] = s[i++];
            k[kl] = '\0';
            const char *v = getenv(k);
            if (v) j += (size_t)snprintf(out + j, 2048 - j, "%s", v);
        } else {
            out[j++] = s[i++];
        }
    }
    out[j] = '\0';
    return out;
}

static char *next_token(char **cursor) {
    char *p = *cursor;
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p || *p == '|') { *cursor = p; return NULL; }

    char buf[2048];
    size_t len = 0;
    char quote = 0;

    while (*p && *p != '|') {
        if (!quote && isspace((unsigned char)*p)) break;
        if ((*p == '\'' || *p == '"') && (!quote || quote == *p)) {
            quote = quote ? 0 : *p;
            p++;
            continue;
        }
        if (quote == '\'') {
            if (len < sizeof(buf) - 1) buf[len++] = *p;
        } else if (*p == '$' && (isalnum((unsigned char)p[1]) || p[1] == '_')) {
            char k[128];
            size_t kl = 0;
            p++;
            while (*p && (isalnum((unsigned char)*p) || *p == '_') && kl < 127)
                k[kl++] = *p++;
            k[kl] = '\0';
            const char *v = getenv(k);
            if (v) {
                size_t vl = strlen(v);
                if (len + vl < sizeof(buf) - 1) { memcpy(buf + len, v, vl); len += vl; }
            }
            continue;
        } else if (len < sizeof(buf) - 1) {
            buf[len++] = *p;
        }
        p++;
    }
    buf[len] = '\0';
    *cursor = p;
    return strdup(buf);
}

int parse_line(char *line, Command cmds[], int max_cmds) {
    int n = 0;
    char *cursor = line;
    while (*cursor && n < max_cmds) {
        cmds[n] = (Command){0};
        int argc = 0;
        char *tok;
        while ((tok = next_token(&cursor)) != NULL) {
            if (!strcmp(tok, "&")) { cmds[n].background = 1; free(tok); }
            else if (!strcmp(tok, "<")) { free(tok); cmds[n].in_file = next_token(&cursor); }
            else if (!strcmp(tok, ">")) { free(tok); cmds[n].out_file = next_token(&cursor); cmds[n].append = 0; }
            else if (!strcmp(tok, ">>")) { free(tok); cmds[n].out_file = next_token(&cursor); cmds[n].append = 1; }
            else if (argc < MAX_ARGS - 1) cmds[n].argv[argc++] = tok;
            else free(tok);
        }
        cmds[n].argv[argc] = NULL;
        if (argc > 0) n++;
        if (*cursor == '|') cursor++;
    }
    (void)expand_vars;
    return n;
}
