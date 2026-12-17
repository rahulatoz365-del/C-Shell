#include "jobs.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    int id;
    pid_t pgid;
    JobState state;
    char *command;
    bool active;
} Job;

#define MAX_JOBS 128

static Job g_jobs[MAX_JOBS];
static int g_next_job_id = 1;

volatile sig_atomic_t g_sigchld_flag = 0;

static void sigchld_handler(int sig) {
    (void)sig;
    g_sigchld_flag = 1;
}

void signals_init_shell(bool interactive) {
    struct sigaction sa_ign;
    memset(&sa_ign, 0, sizeof(sa_ign));
    sa_ign.sa_handler = SIG_IGN;
    sigemptyset(&sa_ign.sa_mask);
    sa_ign.sa_flags = 0;

    if (interactive) {
        sigaction(SIGINT, &sa_ign, NULL);
        sigaction(SIGTSTP, &sa_ign, NULL);
        sigaction(SIGTTIN, &sa_ign, NULL);
        sigaction(SIGTTOU, &sa_ign, NULL);
    }

    struct sigaction sa_chld;
    memset(&sa_chld, 0, sizeof(sa_chld));
    sa_chld.sa_handler = sigchld_handler;
    sigemptyset(&sa_chld.sa_mask);
    sa_chld.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &sa_chld, NULL);
}

void signals_restore_child(void) {
    struct sigaction sa_dfl;
    memset(&sa_dfl, 0, sizeof(sa_dfl));
    sa_dfl.sa_handler = SIG_DFL;
    sigemptyset(&sa_dfl.sa_mask);
    sa_dfl.sa_flags = 0;

    sigaction(SIGINT, &sa_dfl, NULL);
    sigaction(SIGTSTP, &sa_dfl, NULL);
    sigaction(SIGTTIN, &sa_dfl, NULL);
    sigaction(SIGTTOU, &sa_dfl, NULL);
    sigaction(SIGCHLD, &sa_dfl, NULL);
}

int jobs_add(pid_t pgid, const char *command, JobState state) {
    for (int i = 0; i < MAX_JOBS; i++) {
        if (!g_jobs[i].active) {
            g_jobs[i].id = g_next_job_id++;
            g_jobs[i].pgid = pgid;
            g_jobs[i].state = state;
            g_jobs[i].command = strdup(command ? command : "");
            g_jobs[i].active = true;
            return g_jobs[i].id;
        }
    }
    fprintf(stderr, "lsh: job table full\n");
    return -1;
}

static Job *find_job(int job_id) {
    if (job_id <= 0) {
        /* Most recent active job */
        Job *best = NULL;
        for (int i = 0; i < MAX_JOBS; i++) {
            if (g_jobs[i].active && (!best || g_jobs[i].id > best->id)) {
                best = &g_jobs[i];
            }
        }
        return best;
    }
    for (int i = 0; i < MAX_JOBS; i++) {
        if (g_jobs[i].active && g_jobs[i].id == job_id) {
            return &g_jobs[i];
        }
    }
    return NULL;
}

static void remove_job(Job *j) {
    free(j->command);
    j->command = NULL;
    j->active = false;
    bool any = false;
    for (int i = 0; i < MAX_JOBS; i++) {
        if (g_jobs[i].active) {
            any = true;
            break;
        }
    }
    if (!any) {
        g_next_job_id = 1;
    }
}

void jobs_reap(bool announce) {
    g_sigchld_flag = 0;
    int status = 0;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED)) > 0) {
        for (int i = 0; i < MAX_JOBS; i++) {
            if (g_jobs[i].active && g_jobs[i].pgid == pid) {
                if (WIFSTOPPED(status)) {
                    g_jobs[i].state = JOB_STOPPED;
                } else if (WIFEXITED(status) || WIFSIGNALED(status)) {
                    if (announce) {
                        printf("[%d] Done                    %s\n",
                               g_jobs[i].id,
                               g_jobs[i].command ? g_jobs[i].command : "");
                    }
                    remove_job(&g_jobs[i]);
                }
                break;
            }
        }
    }
}

void jobs_print(void) {
    jobs_reap(false);
    for (int i = 0; i < MAX_JOBS; i++) {
        if (g_jobs[i].active) {
            const char *st = g_jobs[i].state == JOB_RUNNING ? "Running" : "Stopped";
            printf("[%d] %-23s %s (pgid %ld)\n",
                   g_jobs[i].id, st,
                   g_jobs[i].command ? g_jobs[i].command : "",
                   (long)g_jobs[i].pgid);
        }
    }
}

int jobs_fg(ShellState *state, int job_id) {
    jobs_reap(false);
    Job *j = find_job(job_id);
    if (!j) {
        fprintf(stderr, "lsh: fg: no such job\n");
        return 1;
    }

    pid_t pgid = j->pgid;
    char *cmd = strdup(j->command ? j->command : "");
    printf("%s\n", cmd ? cmd : "");

    if (state->interactive) {
        tcsetpgrp(STDIN_FILENO, pgid);
    }
    if (j->state == JOB_STOPPED) {
        if (kill(-pgid, SIGCONT) == -1) {
            perror("lsh: kill(SIGCONT)");
        }
    }
    j->state = JOB_RUNNING;

    int status = 0;
    int exit_code = 0;
    while (1) {
        pid_t w = waitpid(-pgid, &status, state->interactive ? WUNTRACED : 0);
        if (w == -1) {
            if (errno == EINTR) continue;
            break;
        }
        if (WIFSTOPPED(status)) {
            j->state = JOB_STOPPED;
            fprintf(stderr, "\n[%d]+ Stopped                 %s\n", j->id, cmd ? cmd : "");
            exit_code = 128 + WSTOPSIG(status);
            break;
        }
        if (WIFEXITED(status)) {
            exit_code = WEXITSTATUS(status);
            remove_job(j);
            break;
        }
        if (WIFSIGNALED(status)) {
            exit_code = 128 + WTERMSIG(status);
            remove_job(j);
            break;
        }
    }

    if (state->interactive) {
        tcsetpgrp(STDIN_FILENO, state->shell_pgid);
    }
    free(cmd);
    return exit_code;
}

int jobs_bg(ShellState *state, int job_id) {
    (void)state;
    jobs_reap(false);
    Job *j = find_job(job_id);
    if (!j) {
        fprintf(stderr, "lsh: bg: no such job\n");
        return 1;
    }
    if (kill(-j->pgid, SIGCONT) == -1) {
        perror("lsh: kill(SIGCONT)");
        return 1;
    }
    j->state = JOB_RUNNING;
    printf("[%d]+ %s &\n", j->id, j->command ? j->command : "");
    return 0;
}

void jobs_free_all(void) {
    for (int i = 0; i < MAX_JOBS; i++) {
        free(g_jobs[i].command);
        g_jobs[i].command = NULL;
        g_jobs[i].active = false;
    }
}
