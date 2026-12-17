#ifndef LSH_BUILTINS_H
#define LSH_BUILTINS_H

#include <stdbool.h>
#include <stddef.h>
#include "shell.h"

bool is_builtin(const char *name);
int run_builtin(ShellState *state, char **args);
const char *const *builtin_list(size_t *count);

#endif /* LSH_BUILTINS_H */
