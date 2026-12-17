#include "builtins.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "jobs.h"
#include "line_editor.h"

extern char **environ;

typedef int (*BuiltinFn)(ShellState *state, char **args);

static int bi_cd(ShellState *state, char **args);
static int bi_help(ShellState *state, char **args);
static int bi_exit(ShellState *state, char **args);
static int bi_export(ShellState *state, char **args);
static int bi_unset(ShellState *state, char **args);
static int bi_history(ShellState *state, char **args);
static int bi_jobs(ShellState *state, char **args);
static int bi_fg(ShellState *state, char **args);
static int bi_bg(ShellState *state, char **args);
static int bi_time(ShellState *state, char **args);

static const char *const g_builtin_names[] = {
    "cd", "help", "exit", "export", "unset", "history", "jobs", "fg", "bg", "time"
};

static const BuiltinFn g_builtin_fns[] = {
    bi_cd, bi_help, bi_exit, bi_export, bi_unset, bi_history, bi_jobs, bi_fg, bi_bg, bi_time
};

#define NUM_BUILTINS (sizeof(g_builtin_names) / sizeof(g_builtin_names[0]))

const char *const *builtin_list(size_t *count) {
    if (count) *count = NUM_BUILTINS;
    return g_builtin_names;
}

bool is_builtin(const char *name) {
    if (!name) return false;
    for (size_t i = 0; i < NUM_BUILTINS; i++) {
        if (strcmp(name, g_builtin_names[i]) == 0) {
            return true;
        }
    }
    return false;
}

int run_builtin(ShellState *state, char **args) {
    for (size_t i = 0; i < NUM_BUILTINS; i++) {
        if (strcmp(args[0], g_builtin_names[i]) == 0) {
            int rc = g_builtin_fns[i](state, args);
            state->last_status = rc;
            return rc;
        }
    }
    return 127;
}

static int bi_cd(ShellState *state, char **args) {
    (void)state;
    const char *target = NULL;
    bool print_new = false;

    if (args[1] == NULL) {
        target = getenv("HOME");
        if (!target) {
            fprintf(stderr, "lsh: cd: HOME not set\n");
            return 1;
        }
    } else if (args[2] != NULL) {
        fprintf(stderr, "lsh: cd: too many arguments\n");
        return 1;
    } else if (strcmp(args[1], "-") == 0) {
        target = getenv("OLDPWD");
        if (!target) {
            fprintf(stderr, "lsh: cd: OLDPWD not set\n");
            return 1;
        }
        print_new = true;
    } else {
        target = args[1];
    }

    char old_cwd[PATH_MAX];
    bool have_old = (getcwd(old_cwd, sizeof(old_cwd)) != NULL);

    if (chdir(target) != 0) {
        perror("lsh: cd");
        return 1;
    }

    if (have_old) {
        setenv("OLDPWD", old_cwd, 1);
    }
    char new_cwd[PATH_MAX];
    if (getcwd(new_cwd, sizeof(new_cwd)) != NULL) {
        setenv("PWD", new_cwd, 1);
        if (print_new) {
            printf("%s\n", new_cwd);
        }
    }
    return 0;
}

static int bi_help(ShellState *state, char **args) {
    (void)state;
    (void)args;
    printf("Rahul Singh's LSH (POSIX Shell in C)\n");
    printf("Features: quotes/escapes, pipes, redirections, chaining (&& || ;),\n");
    printf("          env vars ($VAR $? $$ ~), globbing, job control, history & Tab completion.\n");
    printf("Built-in commands:\n");
    for (size_t i = 0; i < NUM_BUILTINS; i++) {
        printf("  %s\n", g_builtin_names[i]);
    }
    printf("Use 'man <command>' for information on external programs.\n");
    return 0;
}

static int bi_exit(ShellState *state, char **args) {
    int code = state->last_status;
    if (args[1] != NULL) {
        if (args[2] != NULL) {
            fprintf(stderr, "lsh: exit: too many arguments\n");
            return 1;
        }
        char *end = NULL;
        errno = 0;
        long val = strtol(args[1], &end, 10);
        if (errno != 0 || end == args[1] || *end != '\0') {
            fprintf(stderr, "lsh: exit: %s: numeric argument required\n", args[1]);
            state->running = false;
            return 2;
        }
        code = (int)(val & 0xFF);
    }
    state->running = false;
    return code;
}

static int bi_export(ShellState *state, char **args) {
    (void)state;
    if (args[1] == NULL) {
        if (environ) {
            for (char **e = environ; *e != NULL; e++) {
                printf("export %s\n", *e);
            }
        }
        return 0;
    }

    int rc = 0;
    for (size_t i = 1; args[i] != NULL; i++) {
        char *eq = strchr(args[i], '=');
        if (eq) {
            size_t nlen = (size_t)(eq - args[i]);
            if (nlen == 0) {
                fprintf(stderr, "lsh: export: '%s': not a valid identifier\n", args[i]);
                rc = 1;
                continue;
            }
            char *name = malloc(nlen + 1);
            if (!name) return 1;
            memcpy(name, args[i], nlen);
            name[nlen] = '\0';
            if (setenv(name, eq + 1, 1) != 0) {
                perror("lsh: export");
                rc = 1;
            }
            free(name);
        } else {
            /* Exporting an existing or empty variable */
            if (getenv(args[i]) == NULL) {
                setenv(args[i], "", 1);
            }
        }
    }
    return rc;
}

static int bi_unset(ShellState *state, char **args) {
    (void)state;
    if (args[1] == NULL) {
        fprintf(stderr, "lsh: unset: expected variable name\n");
        return 1;
    }
    int rc = 0;
    for (size_t i = 1; args[i] != NULL; i++) {
        if (unsetenv(args[i]) != 0) {
            perror("lsh: unset");
            rc = 1;
        }
    }
    return rc;
}

static int bi_history(ShellState *state, char **args) {
    (void)state;
    (void)args;
    history_print();
    return 0;
}

static int bi_jobs(ShellState *state, char **args) {
    (void)state;
    (void)args;
    jobs_print();
    return 0;
}

static int parse_job_id_arg(char **args, int *out_id) {
    if (args[1] == NULL) {
        *out_id = 0;
        return 0;
    }
    const char *s = args[1][0] == '%' ? args[1] + 1 : args[1];
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v <= 0 || v > INT_MAX) {
        fprintf(stderr, "lsh: %s: invalid job id '%s'\n", args[0], args[1]);
        return -1;
    }
    *out_id = (int)v;
    return 0;
}

static int bi_fg(ShellState *state, char **args) {
    int jid = 0;
    if (parse_job_id_arg(args, &jid) != 0) return 1;
    return jobs_fg(state, jid);
}

static int bi_bg(ShellState *state, char **args) {
    int jid = 0;
    if (parse_job_id_arg(args, &jid) != 0) return 1;
    return jobs_bg(state, jid);
}

static double tv_to_sec(struct timeval tv) {
    return (double)tv.tv_sec + (double)tv.tv_usec / 1e6;
}

static int bi_time(ShellState *state, char **args) {
    if (args[1] == NULL) {
        fprintf(stderr, "lsh: time: usage: time <command> [args...]\n");
        return 1;
    }

    struct timespec ts_start, ts_end;
    struct rusage ru_before, ru_after;
    clock_gettime(CLOCK_MONOTONIC, &ts_start);
    getrusage(RUSAGE_CHILDREN, &ru_before);

    int cmd_rc = 0;
    if (is_builtin(args[1])) {
        cmd_rc = run_builtin(state, &args[1]);
    } else {
        fflush(stdout);
        fflush(stderr);
        pid_t pid = fork();
        if (pid == 0) {
            signals_restore_child();
            execvp(args[1], &args[1]);
            fprintf(stderr, "lsh: %s: %s\n", args[1], strerror(errno));
            _exit(errno == ENOENT ? 127 : 126);
        } else if (pid < 0) {
            perror("lsh: time: fork");
            return 1;
        } else {
            int status = 0;
            while (1) {
                pid_t w = waitpid(pid, &status, 0);
                if (w == -1) {
                    if (errno == EINTR) continue;
                    perror("lsh: time: waitpid");
                    cmd_rc = 1;
                    break;
                }
                if (WIFEXITED(status)) {
                    cmd_rc = WEXITSTATUS(status);
                    break;
                }
                if (WIFSIGNALED(status)) {
                    cmd_rc = 128 + WTERMSIG(status);
                    break;
                }
            }
        }
    }

    clock_gettime(CLOCK_MONOTONIC, &ts_end);
    getrusage(RUSAGE_CHILDREN, &ru_after);

    double wall = (double)(ts_end.tv_sec - ts_start.tv_sec) +
                  (double)(ts_end.tv_nsec - ts_start.tv_nsec) / 1e9;
    double user = tv_to_sec(ru_after.ru_utime) - tv_to_sec(ru_before.ru_utime);
    double sys = tv_to_sec(ru_after.ru_stime) - tv_to_sec(ru_before.ru_stime);

    fprintf(stderr, "\nreal\t%.4fs\nuser\t%.4fs\nsys\t%.4fs\nmaxrss\t%ld KB\n",
            wall, user, sys, ru_after.ru_maxrss);
    return cmd_rc;
}
