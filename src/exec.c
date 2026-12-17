#include "exec.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "builtins.h"
#include "expand.h"
#include "jobs.h"

static int apply_redirections(const SimpleCmd *cmd, const ShellState *state) {
    for (size_t i = 0; i < cmd->redir_count; i++) {
        const Redir *r = &cmd->redirs[i];
        if (r->type == REDIR_ERR_TO_OUT) {
            if (dup2(STDOUT_FILENO, STDERR_FILENO) == -1) {
                perror("lsh: dup2");
                return -1;
            }
            continue;
        }

        char *path = expand_word_scalar(&r->target, state);
        if (!path) {
            fprintf(stderr, "lsh: out of memory expanding redirection target\n");
            return -1;
        }

        int fd = -1;
        int target_fd = STDOUT_FILENO;
        if (r->type == REDIR_IN) {
            fd = open(path, O_RDONLY);
            target_fd = STDIN_FILENO;
        } else if (r->type == REDIR_OUT) {
            fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            target_fd = STDOUT_FILENO;
        } else if (r->type == REDIR_APPEND) {
            fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
            target_fd = STDOUT_FILENO;
        } else if (r->type == REDIR_ERR) {
            fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            target_fd = STDERR_FILENO;
        }

        if (fd == -1) {
            fprintf(stderr, "lsh: %s: %s\n", path, strerror(errno));
            free(path);
            return -1;
        }
        free(path);

        if (dup2(fd, target_fd) == -1) {
            perror("lsh: dup2");
            close(fd);
            return -1;
        }
        close(fd);
    }
    return 0;
}

static int run_single_builtin(ShellState *state, const SimpleCmd *cmd, char **argv) {
    int saved_in = -1, saved_out = -1, saved_err = -1;
    if (cmd->redir_count > 0) {
        saved_in = dup(STDIN_FILENO);
        saved_out = dup(STDOUT_FILENO);
        saved_err = dup(STDERR_FILENO);
        if (saved_in == -1 || saved_out == -1 || saved_err == -1) {
            perror("lsh: dup");
            if (saved_in != -1) close(saved_in);
            if (saved_out != -1) close(saved_out);
            if (saved_err != -1) close(saved_err);
            state->last_status = 1;
            return 1;
        }
        if (apply_redirections(cmd, state) != 0) {
            dup2(saved_in, STDIN_FILENO);
            dup2(saved_out, STDOUT_FILENO);
            dup2(saved_err, STDERR_FILENO);
            close(saved_in);
            close(saved_out);
            close(saved_err);
            state->last_status = 1;
            return 1;
        }
    }

    int rc = run_builtin(state, argv);
    fflush(stdout);
    fflush(stderr);

    if (cmd->redir_count > 0) {
        dup2(saved_in, STDIN_FILENO);
        dup2(saved_out, STDOUT_FILENO);
        dup2(saved_err, STDERR_FILENO);
        close(saved_in);
        close(saved_out);
        close(saved_err);
    }
    return rc;
}

int execute_pipeline(ShellState *state, const Pipeline *pl) {
    if (pl->cmd_count == 0) {
        return 0;
    }

    /* Fast path: single foreground built-in executes in parent process */
    if (pl->cmd_count == 1 && !pl->is_background) {
        char **argv = NULL;
        if (expand_cmd_argv(&pl->cmds[0], state, &argv) != 0) {
            state->last_status = 1;
            return 1;
        }
        if (argv[0] == NULL) {
            free_argv(argv);
            state->last_status = 0;
            return 0;
        }
        if (is_builtin(argv[0])) {
            int rc = run_single_builtin(state, &pl->cmds[0], argv);
            free_argv(argv);
            return rc;
        }
        free_argv(argv);
    }

    size_t n = pl->cmd_count;
    pid_t *pids = calloc(n, sizeof(pid_t));
    if (!pids) {
        fprintf(stderr, "lsh: out of memory\n");
        state->last_status = 1;
        return 1;
    }

    int prev_read = -1;
    pid_t pgid = 0;

    for (size_t i = 0; i < n; i++) {
        int pipefd[2] = {-1, -1};
        if (i + 1 < n) {
            if (pipe(pipefd) == -1) {
                perror("lsh: pipe");
                if (prev_read != -1) close(prev_read);
                free(pids);
                state->last_status = 1;
                return 1;
            }
        }

        char **argv = NULL;
        if (expand_cmd_argv(&pl->cmds[i], state, &argv) != 0) {
            if (prev_read != -1) close(prev_read);
            if (pipefd[0] != -1) close(pipefd[0]);
            if (pipefd[1] != -1) close(pipefd[1]);
            free(pids);
            state->last_status = 1;
            return 1;
        }

        fflush(stdout);
        fflush(stderr);

        pid_t pid = fork();
        if (pid == 0) {
            /* Child process */
            signals_restore_child();
            pid_t child_pgid = (pgid == 0) ? getpid() : pgid;
            setpgid(0, child_pgid);

            if (prev_read != -1) {
                if (dup2(prev_read, STDIN_FILENO) == -1) {
                    perror("lsh: dup2");
                    _exit(1);
                }
                close(prev_read);
            }
            if (i + 1 < n) {
                close(pipefd[0]);
                if (dup2(pipefd[1], STDOUT_FILENO) == -1) {
                    perror("lsh: dup2");
                    _exit(1);
                }
                close(pipefd[1]);
            }

            if (apply_redirections(&pl->cmds[i], state) != 0) {
                _exit(1);
            }

            if (argv[0] == NULL) {
                _exit(0);
            }

            if (is_builtin(argv[0])) {
                int rc = run_builtin(state, argv);
                fflush(stdout);
                fflush(stderr);
                _exit(rc);
            }

            execvp(argv[0], argv);
            fprintf(stderr, "lsh: %s: %s\n", argv[0], strerror(errno));
            _exit(errno == ENOENT ? 127 : 126);
        } else if (pid < 0) {
            perror("lsh: fork");
            free_argv(argv);
            if (prev_read != -1) close(prev_read);
            if (pipefd[0] != -1) close(pipefd[0]);
            if (pipefd[1] != -1) close(pipefd[1]);
            free(pids);
            state->last_status = 1;
            return 1;
        } else {
            /* Parent process */
            free_argv(argv);
            if (pgid == 0) {
                pgid = pid;
            }
            setpgid(pid, pgid);
            pids[i] = pid;

            if (prev_read != -1) {
                close(prev_read);
            }
            if (i + 1 < n) {
                close(pipefd[1]);
                prev_read = pipefd[0];
            } else {
                prev_read = -1;
            }
        }
    }

    if (prev_read != -1) {
        close(prev_read);
    }

    if (pl->is_background) {
        int jid = jobs_add(pgid, pl->raw_label ? pl->raw_label : "", JOB_RUNNING);
        if (state->interactive) {
            printf("[%d] %ld\n", jid, (long)pgid);
        }
        state->last_status = 0;
        free(pids);
        return 0;
    }

    if (state->interactive) {
        tcsetpgrp(STDIN_FILENO, pgid);
    }

    int last_cmd_status = 0;
    bool stopped = false;

    for (size_t i = 0; i < n; i++) {
        int status = 0;
        while (1) {
            pid_t w = waitpid(pids[i], &status, state->interactive ? WUNTRACED : 0);
            if (w == -1) {
                if (errno == EINTR) {
                    continue;
                }
                if (errno != ECHILD) {
                    perror("lsh: waitpid");
                }
                break;
            }
            if (WIFSTOPPED(status)) {
                stopped = true;
                int jid = jobs_add(pgid, pl->raw_label ? pl->raw_label : "", JOB_STOPPED);
                fprintf(stderr, "\n[%d]+ Stopped                 %s\n",
                        jid, pl->raw_label ? pl->raw_label : "");
                last_cmd_status = 128 + WSTOPSIG(status);
                break;
            }
            if (WIFEXITED(status)) {
                if (i == n - 1) {
                    last_cmd_status = WEXITSTATUS(status);
                }
                break;
            }
            if (WIFSIGNALED(status)) {
                if (i == n - 1) {
                    last_cmd_status = 128 + WTERMSIG(status);
                }
                break;
            }
        }
        if (stopped) {
            break;
        }
    }

    if (state->interactive) {
        tcsetpgrp(STDIN_FILENO, state->shell_pgid);
    }

    free(pids);
    state->last_status = last_cmd_status;
    return last_cmd_status;
}

int execute_chain(ShellState *state, const CmdChain *chain) {
    for (size_t i = 0; i < chain->count && state->running; i++) {
        if (i > 0) {
            ChainOp prev_op = chain->ops[i - 1];
            if (prev_op == CHAIN_AND && state->last_status != 0) {
                continue;
            }
            if (prev_op == CHAIN_OR && state->last_status == 0) {
                continue;
            }
        }
        execute_pipeline(state, &chain->pipelines[i]);
    }
    return state->last_status;
}
