#ifndef LSH_SHELL_H
#define LSH_SHELL_H

#include <stdbool.h>
#include <sys/types.h>

typedef struct {
    int last_status;
    bool running;
    bool interactive;
    pid_t shell_pgid;
} ShellState;

void shell_init(ShellState *state, bool interactive);
int shell_run_line(ShellState *state, const char *line);
int shell_run_file(ShellState *state, const char *filepath);

#endif /* LSH_SHELL_H */
