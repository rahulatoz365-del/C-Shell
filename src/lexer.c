#include "lexer.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    uint8_t *qmask;
    size_t len;
    size_t cap;
    bool active; /* True once we've started a word (even empty quotes "") */
} WordBuf;

static void wordbuf_init(WordBuf *wb) {
    wb->data = NULL;
    wb->qmask = NULL;
    wb->len = 0;
    wb->cap = 0;
    wb->active = false;
}

static void wordbuf_free(WordBuf *wb) {
    free(wb->data);
    free(wb->qmask);
    wordbuf_init(wb);
}

static int wordbuf_push(WordBuf *wb, char c, uint8_t qm) {
    if (wb->len + 1 >= wb->cap) {
        size_t new_cap = wb->cap == 0 ? 32 : wb->cap * 2;
        char *new_data = realloc(wb->data, new_cap);
        if (!new_data) {
            return -1;
        }
        wb->data = new_data;
        uint8_t *new_qmask = realloc(wb->qmask, new_cap);
        if (!new_qmask) {
            return -1;
        }
        wb->qmask = new_qmask;
        wb->cap = new_cap;
    }
    wb->data[wb->len] = c;
    wb->qmask[wb->len] = qm;
    wb->len++;
    wb->data[wb->len] = '\0';
    wb->qmask[wb->len] = QMASK_UNQUOTED;
    wb->active = true;
    return 0;
}

static int tokenlist_push(TokenList *list, Token tok) {
    if (list->count >= list->capacity) {
        size_t new_cap = list->capacity == 0 ? 16 : list->capacity * 2;
        Token *tmp = realloc(list->items, new_cap * sizeof(Token));
        if (!tmp) {
            return -1;
        }
        list->items = tmp;
        list->capacity = new_cap;
    }
    list->items[list->count++] = tok;
    return 0;
}

static int flush_word(WordBuf *wb, TokenList *list) {
    if (!wb->active) {
        return 0;
    }
    if (!wb->data) {
        wb->data = calloc(1, 1);
        wb->qmask = calloc(1, 1);
        if (!wb->data || !wb->qmask) {
            return -1;
        }
    }
    Token tok;
    tok.type = TOK_WORD;
    tok.text = wb->data;
    tok.qmask = wb->qmask;
    tok.len = wb->len;
    if (tokenlist_push(list, tok) != 0) {
        return -1;
    }
    /* Ownership transferred to TokenList */
    wordbuf_init(wb);
    return 0;
}

static int emit_op(TokenList *list, TokenType type) {
    Token tok;
    tok.type = type;
    tok.text = NULL;
    tok.qmask = NULL;
    tok.len = 0;
    return tokenlist_push(list, tok);
}

int lex_line(const char *line, TokenList *out) {
    out->items = NULL;
    out->count = 0;
    out->capacity = 0;

    enum { ST_NORMAL, ST_SINGLE, ST_DOUBLE } state = ST_NORMAL;
    WordBuf wb;
    wordbuf_init(&wb);

    size_t i = 0;
    while (line[i] != '\0') {
        char c = line[i];

        if (state == ST_NORMAL) {
            /* Comment outside quotes */
            if (c == '#' && !wb.active) {
                break;
            }
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\a') {
                if (flush_word(&wb, out) != 0) {
                    goto oom;
                }
                i++;
                continue;
            }
            if (c == '\'') {
                wb.active = true;
                state = ST_SINGLE;
                i++;
                continue;
            }
            if (c == '"') {
                wb.active = true;
                state = ST_DOUBLE;
                i++;
                continue;
            }
            if (c == '\\') {
                if (line[i + 1] == '\0') {
                    fprintf(stderr, "lsh: syntax error: trailing backslash\n");
                    goto fail;
                }
                if (wordbuf_push(&wb, line[i + 1], QMASK_ESCAPED) != 0) {
                    goto oom;
                }
                i += 2;
                continue;
            }

            /* 2>&1 and 2> when at token start */
            if (!wb.active && c == '2' && line[i + 1] == '>') {
                if (line[i + 2] == '&' && line[i + 3] == '1') {
                    if (emit_op(out, TOK_ERR_TO_OUT) != 0) {
                        goto oom;
                    }
                    i += 4;
                    continue;
                }
                if (emit_op(out, TOK_REDIR_ERR) != 0) {
                    goto oom;
                }
                i += 2;
                continue;
            }

            /* Multi-char and single-char operators */
            if (c == '|' || c == '&' || c == '>' || c == '<' || c == ';') {
                if (flush_word(&wb, out) != 0) {
                    goto oom;
                }
                if (c == '|' && line[i + 1] == '|') {
                    if (emit_op(out, TOK_OR) != 0) goto oom;
                    i += 2;
                } else if (c == '|') {
                    if (emit_op(out, TOK_PIPE) != 0) goto oom;
                    i++;
                } else if (c == '&' && line[i + 1] == '&') {
                    if (emit_op(out, TOK_AND) != 0) goto oom;
                    i += 2;
                } else if (c == '&') {
                    if (emit_op(out, TOK_BG) != 0) goto oom;
                    i++;
                } else if (c == '>' && line[i + 1] == '>') {
                    if (emit_op(out, TOK_REDIR_APPEND) != 0) goto oom;
                    i += 2;
                } else if (c == '>') {
                    if (emit_op(out, TOK_REDIR_OUT) != 0) goto oom;
                    i++;
                } else if (c == '<') {
                    if (emit_op(out, TOK_REDIR_IN) != 0) goto oom;
                    i++;
                } else {
                    if (emit_op(out, TOK_SEMI) != 0) goto oom;
                    i++;
                }
                continue;
            }

            if (wordbuf_push(&wb, c, QMASK_UNQUOTED) != 0) {
                goto oom;
            }
            i++;
        } else if (state == ST_SINGLE) {
            if (c == '\'') {
                state = ST_NORMAL;
                i++;
                continue;
            }
            if (wordbuf_push(&wb, c, QMASK_SINGLE) != 0) {
                goto oom;
            }
            i++;
        } else { /* ST_DOUBLE */
            if (c == '"') {
                state = ST_NORMAL;
                i++;
                continue;
            }
            if (c == '\\') {
                char next = line[i + 1];
                if (next == '\0') {
                    fprintf(stderr, "lsh: syntax error: unclosed double quote\n");
                    goto fail;
                }
                if (next == '"' || next == '\\' || next == '$' || next == '`') {
                    if (wordbuf_push(&wb, next, QMASK_ESCAPED) != 0) {
                        goto oom;
                    }
                    i += 2;
                    continue;
                }
            }
            if (wordbuf_push(&wb, c, QMASK_DOUBLE) != 0) {
                goto oom;
            }
            i++;
        }
    }

    if (state == ST_SINGLE) {
        fprintf(stderr, "lsh: syntax error: unclosed single quote\n");
        goto fail;
    }
    if (state == ST_DOUBLE) {
        fprintf(stderr, "lsh: syntax error: unclosed double quote\n");
        goto fail;
    }
    if (flush_word(&wb, out) != 0) {
        goto oom;
    }
    return 0;

oom:
    fprintf(stderr, "lsh: out of memory in lexer\n");
fail:
    wordbuf_free(&wb);
    token_list_free(out);
    return -1;
}

void token_list_free(TokenList *list) {
    if (!list) {
        return;
    }
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].text);
        free(list->items[i].qmask);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}
