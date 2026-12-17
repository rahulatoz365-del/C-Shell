#include "shell.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "exec.h"
#include "jobs.h"
#include "lexer.h"
#include "line_editor.h"
#include "parser.h"

void shell_init(ShellState *state, bool interactive) {
    state->last_status = 0;
    state->running = true;
    state->interactive = interactive;
    state->shell_pgid = getpid();

    signals_init_shell(interactive);

    if (interactive) {
        if (setpgid(state->shell_pgid, state->shell_pgid) == 0) {
            tcsetpgrp(STDIN_FILENO, state->shell_pgid);
        }
    }
}

int shell_run_line(ShellState *state, const char *line) {
    if (!line || line[0] == '\0') {
        return state->last_status;
    }

    TokenList tokens;
    if (lex_line(line, &tokens) != 0) {
        state->last_status = 2;
        return 2;
    }
    if (tokens.count == 0) {
        token_list_free(&tokens);
        return state->last_status;
    }

    CmdChain chain;
    if (parse_tokens(&tokens, &chain) != 0) {
        token_list_free(&tokens);
        state->last_status = 2;
        return 2;
    }
    token_list_free(&tokens);

    int rc = execute_chain(state, &chain);
    ast_free(&chain);
    return rc;
}

int shell_run_file(ShellState *state, const char *filepath) {
    FILE *fp = fopen(filepath, "r");
    if (!fp) {
        fprintf(stderr, "lsh: %s: %s\n", filepath, strerror(errno));
        state->last_status = 127;
        return 127;
    }

    char *line = NULL;
    while (state->running && (line = line_editor_readline(fp, false)) != NULL) {
        shell_run_line(state, line);
        free(line);
        if (g_sigchld_flag) {
            jobs_reap(false);
        }
    }

    fclose(fp);
    return state->last_status;
}

static void source_rc_file(ShellState *state) {
    const char *home = getenv("HOME");
    if (!home) return;
    char rc_path[PATH_MAX];
    snprintf(rc_path, sizeof(rc_path), "%s/.lshrc", home);
    if (access(rc_path, R_OK) == 0) {
        shell_run_file(state, rc_path);
    }
}

int main(int argc, char **argv) {
    ShellState state;

    if (argc > 1) {
        shell_init(&state, false);
        int rc = shell_run_file(&state, argv[1]);
        jobs_reap(false);
        jobs_free_all();
        history_free();
        return rc;
    }

    bool interactive = isatty(STDIN_FILENO) != 0;
    shell_init(&state, interactive);

    if (interactive) {
        source_rc_file(&state);
    }

    while (state.running) {
        if (g_sigchld_flag) {
            jobs_reap(interactive);
        }
        char *line = line_editor_readline(stdin, interactive);
        if (line == NULL) {
            break;
        }
        if (interactive) {
            history_add(line);
        }
        shell_run_line(&state, line);
        free(line);
    }

    jobs_reap(false);
    jobs_free_all();
    history_free();
    return state.last_status;
}
