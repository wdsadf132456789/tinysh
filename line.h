#ifndef TINYSH_LINE_H
#define TINYSH_LINE_H

#include <stdio.h>

char *line_read(const char *prompt);
void line_history_add(const char *line);
void line_history_load(const char *path);
void line_history_save(const char *path);
void line_history_print(FILE *out);
void line_history_clear(void);
int line_history_count(void);

#endif
