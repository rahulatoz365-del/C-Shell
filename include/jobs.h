#ifndef LSH_JOBS_H
#define LSH_JOBS_H

#include <stdbool.h>
#include <signal.h>
#include <sys/types.h>
#include "shell.h"

typedef enum {
    JOB_RUNNING,
    JOB_STOPPED,
    JOB_DONE
} JobState;

extern volatile sig_atomic_t g_sigchld_flag;

void signals_init_shell(bool interactive);
void signals_restore_child(void);

int jobs_add(pid_t pgid, const char *command, JobState state);
void jobs_reap(bool announce);
void jobs_print(void);
int jobs_fg(ShellState *state, int job_id);
int jobs_bg(ShellState *state, int job_id);
void jobs_free_all(void);

#endif /* LSH_JOBS_H */
