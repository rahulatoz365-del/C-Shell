#ifndef LSH_LINE_EDITOR_H
#define LSH_LINE_EDITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* Reads a line from stream (raw mode if interactive TTY, else getline).
 * Returns heap-allocated line without trailing newline, or NULL on EOF. */
char *line_editor_readline(FILE *stream, bool interactive);

void history_add(const char *line);
void history_print(void);
void history_free(void);

#endif /* LSH_LINE_EDITOR_H */
