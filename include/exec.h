#ifndef LSH_EXEC_H
#define LSH_EXEC_H

#include "parser.h"
#include "shell.h"

int execute_chain(ShellState *state, const CmdChain *chain);
int execute_pipeline(ShellState *state, const Pipeline *pl);

#endif /* LSH_EXEC_H */
