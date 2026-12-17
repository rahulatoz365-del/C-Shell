#ifndef LSH_EXPAND_H
#define LSH_EXPAND_H

#include <stddef.h>
#include "parser.h"
#include "shell.h"

/* Expands a single word (tilde + variables, no globbing). Caller frees result. */
char *expand_word_scalar(const Word *w, const ShellState *state);

/* Expands a command's words into a NULL-terminated argv array (with globbing).
 * Caller frees via free_argv(). Returns 0 on success, -1 on error. */
int expand_cmd_argv(const SimpleCmd *cmd, const ShellState *state, char ***out_argv);
void free_argv(char **argv);

#endif /* LSH_EXPAND_H */
