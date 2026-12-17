#include "expand.h"

#include <ctype.h>
#include <glob.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

static int sb_push_char(StrBuf *sb, char c) {
    if (sb->len + 1 >= sb->cap) {
        size_t ncap = sb->cap == 0 ? 32 : sb->cap * 2;
        char *tmp = realloc(sb->data, ncap);
        if (!tmp) return -1;
        sb->data = tmp;
        sb->cap = ncap;
    }
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
    return 0;
}

static int sb_push_str(StrBuf *sb, const char *s) {
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (sb_push_char(sb, s[i]) != 0) return -1;
    }
    return 0;
}

static bool is_var_start(char c) {
    return isalpha((unsigned char)c) || c == '_';
}

static bool is_var_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static bool word_has_unquoted_glob(const Word *w) {
    for (size_t i = 0; i < w->len; i++) {
        if (w->qmask[i] == QMASK_UNQUOTED && (w->text[i] == '*' || w->text[i] == '?')) {
            return true;
        }
    }
    return false;
}

char *expand_word_scalar(const Word *w, const ShellState *state) {
    StrBuf sb = {NULL, 0, 0};
    if (sb_push_str(&sb, "") != 0) {
        return NULL;
    }

    size_t i = 0;

    /* Tilde expansion at start of unquoted word */
    if (w->len > 0 && w->text[0] == '~' && w->qmask[0] == QMASK_UNQUOTED &&
        (w->len == 1 || (w->text[1] == '/' && w->qmask[1] == QMASK_UNQUOTED))) {
        const char *home = getenv("HOME");
        if (home) {
            if (sb_push_str(&sb, home) != 0) goto oom;
            i = 1;
        }
    }

    while (i < w->len) {
        char c = w->text[i];
        uint8_t qm = w->qmask[i];

        if (c == '$' && (qm == QMASK_UNQUOTED || qm == QMASK_DOUBLE)) {
            if (i + 1 < w->len && w->text[i + 1] == '?' &&
                (w->qmask[i + 1] == QMASK_UNQUOTED || w->qmask[i + 1] == QMASK_DOUBLE)) {
                char num[32];
                snprintf(num, sizeof(num), "%d", state->last_status);
                if (sb_push_str(&sb, num) != 0) goto oom;
                i += 2;
                continue;
            }
            if (i + 1 < w->len && w->text[i + 1] == '$' &&
                (w->qmask[i + 1] == QMASK_UNQUOTED || w->qmask[i + 1] == QMASK_DOUBLE)) {
                char num[32];
                snprintf(num, sizeof(num), "%ld", (long)getpid());
                if (sb_push_str(&sb, num) != 0) goto oom;
                i += 2;
                continue;
            }
            if (i + 1 < w->len && w->text[i + 1] == '{' &&
                (w->qmask[i + 1] == QMASK_UNQUOTED || w->qmask[i + 1] == QMASK_DOUBLE)) {
                size_t start = i + 2;
                size_t end = start;
                while (end < w->len && w->text[end] != '}') {
                    end++;
                }
                if (end < w->len && end > start) {
                    size_t nlen = end - start;
                    char *name = malloc(nlen + 1);
                    if (!name) goto oom;
                    memcpy(name, w->text + start, nlen);
                    name[nlen] = '\0';
                    const char *val = getenv(name);
                    free(name);
                    if (val && sb_push_str(&sb, val) != 0) goto oom;
                    i = end + 1;
                    continue;
                }
            }
            if (i + 1 < w->len && is_var_start(w->text[i + 1]) &&
                (w->qmask[i + 1] == QMASK_UNQUOTED || w->qmask[i + 1] == QMASK_DOUBLE)) {
                size_t start = i + 1;
                size_t end = start + 1;
                while (end < w->len && is_var_char(w->text[end]) &&
                       (w->qmask[end] == QMASK_UNQUOTED || w->qmask[end] == QMASK_DOUBLE)) {
                    end++;
                }
                size_t nlen = end - start;
                char *name = malloc(nlen + 1);
                if (!name) goto oom;
                memcpy(name, w->text + start, nlen);
                name[nlen] = '\0';
                const char *val = getenv(name);
                free(name);
                if (val && sb_push_str(&sb, val) != 0) goto oom;
                i = end;
                continue;
            }
        }

        if (sb_push_char(&sb, c) != 0) goto oom;
        i++;
    }

    return sb.data;

oom:
    free(sb.data);
    return NULL;
}

static int argv_push(char ***argv, size_t *count, size_t *cap, char *str) {
    if (*count + 1 >= *cap) {
        size_t ncap = *cap == 0 ? 16 : (*cap) * 2;
        char **tmp = realloc(*argv, ncap * sizeof(char *));
        if (!tmp) return -1;
        *argv = tmp;
        *cap = ncap;
    }
    (*argv)[(*count)++] = str;
    (*argv)[*count] = NULL;
    return 0;
}

int expand_cmd_argv(const SimpleCmd *cmd, const ShellState *state, char ***out_argv) {
    char **argv = NULL;
    size_t count = 0;
    size_t cap = 0;

    for (size_t i = 0; i < cmd->word_count; i++) {
        const Word *w = &cmd->words[i];
        char *expanded = expand_word_scalar(w, state);
        if (!expanded) {
            goto fail;
        }

        if (word_has_unquoted_glob(w)) {
            glob_t g;
            memset(&g, 0, sizeof(g));
            int grc = glob(expanded, GLOB_NOCHECK, NULL, &g);
            if (grc == 0) {
                free(expanded);
                for (size_t m = 0; m < g.gl_pathc; m++) {
                    char *dup = strdup(g.gl_pathv[m]);
                    if (!dup || argv_push(&argv, &count, &cap, dup) != 0) {
                        free(dup);
                        globfree(&g);
                        goto fail;
                    }
                }
                globfree(&g);
                continue;
            }
            globfree(&g);
        }

        if (argv_push(&argv, &count, &cap, expanded) != 0) {
            free(expanded);
            goto fail;
        }
    }

    if (!argv) {
        argv = calloc(1, sizeof(char *));
        if (!argv) return -1;
    }
    *out_argv = argv;
    return 0;

fail:
    free_argv(argv);
    *out_argv = NULL;
    return -1;
}

void free_argv(char **argv) {
    if (!argv) return;
    for (size_t i = 0; argv[i] != NULL; i++) {
        free(argv[i]);
    }
    free(argv);
}
