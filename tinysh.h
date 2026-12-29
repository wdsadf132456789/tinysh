#ifndef TINYSH_H
#define TINYSH_H

#define TINYSH_VERSION "0.5"

#define MAX_ARGS 64
#define MAX_CMDS 16
#define MAX_REDIRS 16

typedef enum {
    REDIR_IN = 0,
    REDIR_OUT,
    REDIR_DUP
} RedirKind;

typedef struct {
    RedirKind kind;
    int fd;         /* descriptor being redirected: 0, 1, 2, ... (-1 = both) */
    int dup_fd;     /* source descriptor for REDIR_DUP */
    int append;
    char *file;     /* NULL for REDIR_DUP */
} Redirect;

typedef struct {
    char *argv[MAX_ARGS];
    int argc;
    Redirect redirs[MAX_REDIRS];
    int nredirs;
} Command;

typedef struct {
    Command cmds[MAX_CMDS];
    int ncmds;
    int background;
    int sep;        /* SEP_* that follows this pipeline */
} Pipeline;

enum {
    SEP_END = 0,
    SEP_SEQ,
    SEP_AND,
    SEP_OR
};

typedef struct {
    const char *cursor;
    int last_sep;
} ParseState;

extern int g_last_status;
extern int g_exit_requested;
extern int g_return_requested;
extern int g_interactive;
extern long g_last_bg_pid;
extern const char *const g_builtin_names[];

void parse_init(ParseState *ps, const char *line);
int parse_next(ParseState *ps, Pipeline *out); /* 1 = pipeline, 0 = end, -1 = error */
void free_pipeline(Pipeline *p);

int run_commands(const char *line, int prevalidate);
char *capture_command(const char *cmd); /* malloc'd output; NULL on failure */
char *expand_aliases(const char *line); /* malloc'd, aliases expanded */
int alias_load(void);   /* load aliases from ~/.tinysh_aliases */
int alias_save(void);   /* save aliases to ~/.tinysh_aliases */

int run_pipeline(Command cmds[], int n, int background);
int run_builtin(const Command *cmd);
int is_builtin(const char *name);
void shell_signals(void);
void state_auto_checkpoint(const char *line);

#endif
