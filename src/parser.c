#include "parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int word_clone(const Token *tok, Word *out) {
    out->text = malloc(tok->len + 1);
    out->qmask = malloc(tok->len + 1);
    if (!out->text || !out->qmask) {
        free(out->text);
        free(out->qmask);
        out->text = NULL;
        out->qmask = NULL;
        out->len = 0;
        return -1;
    }
    memcpy(out->text, tok->text, tok->len + 1);
    memcpy(out->qmask, tok->qmask, tok->len + 1);
    out->len = tok->len;
    return 0;
}

static void word_free(Word *w) {
    free(w->text);
    free(w->qmask);
    w->text = NULL;
    w->qmask = NULL;
    w->len = 0;
}

static void simple_cmd_free(SimpleCmd *cmd) {
    for (size_t i = 0; i < cmd->word_count; i++) {
        word_free(&cmd->words[i]);
    }
    free(cmd->words);
    for (size_t i = 0; i < cmd->redir_count; i++) {
        word_free(&cmd->redirs[i].target);
    }
    free(cmd->redirs);
    memset(cmd, 0, sizeof(*cmd));
}

static void pipeline_free(Pipeline *pl) {
    for (size_t i = 0; i < pl->cmd_count; i++) {
        simple_cmd_free(&pl->cmds[i]);
    }
    free(pl->cmds);
    free(pl->raw_label);
    memset(pl, 0, sizeof(*pl));
}

void ast_free(CmdChain *chain) {
    if (!chain) {
        return;
    }
    for (size_t i = 0; i < chain->count; i++) {
        pipeline_free(&chain->pipelines[i]);
    }
    free(chain->pipelines);
    free(chain->ops);
    memset(chain, 0, sizeof(*chain));
}

static int cmd_add_word(SimpleCmd *cmd, const Token *tok) {
    if (cmd->word_count >= cmd->word_cap) {
        size_t ncap = cmd->word_cap == 0 ? 8 : cmd->word_cap * 2;
        Word *tmp = realloc(cmd->words, ncap * sizeof(Word));
        if (!tmp) return -1;
        cmd->words = tmp;
        cmd->word_cap = ncap;
    }
    if (word_clone(tok, &cmd->words[cmd->word_count]) != 0) {
        return -1;
    }
    cmd->word_count++;
    return 0;
}

static int cmd_add_redir(SimpleCmd *cmd, RedirType type, const Token *target_tok) {
    if (cmd->redir_count >= cmd->redir_cap) {
        size_t ncap = cmd->redir_cap == 0 ? 4 : cmd->redir_cap * 2;
        Redir *tmp = realloc(cmd->redirs, ncap * sizeof(Redir));
        if (!tmp) return -1;
        cmd->redirs = tmp;
        cmd->redir_cap = ncap;
    }
    Redir r;
    memset(&r, 0, sizeof(r));
    r.type = type;
    if (target_tok) {
        if (word_clone(target_tok, &r.target) != 0) {
            return -1;
        }
    }
    cmd->redirs[cmd->redir_count++] = r;
    return 0;
}

static int pipeline_add_cmd(Pipeline *pl, SimpleCmd cmd) {
    if (pl->cmd_count >= pl->cmd_cap) {
        size_t ncap = pl->cmd_cap == 0 ? 4 : pl->cmd_cap * 2;
        SimpleCmd *tmp = realloc(pl->cmds, ncap * sizeof(SimpleCmd));
        if (!tmp) return -1;
        pl->cmds = tmp;
        pl->cmd_cap = ncap;
    }
    pl->cmds[pl->cmd_count++] = cmd;
    return 0;
}

static int chain_add_pipeline(CmdChain *chain, Pipeline pl, ChainOp op) {
    if (chain->count >= chain->cap) {
        size_t ncap = chain->cap == 0 ? 4 : chain->cap * 2;
        Pipeline *ptmp = realloc(chain->pipelines, ncap * sizeof(Pipeline));
        if (!ptmp) return -1;
        chain->pipelines = ptmp;
        ChainOp *otmp = realloc(chain->ops, ncap * sizeof(ChainOp));
        if (!otmp) return -1;
        chain->ops = otmp;
        chain->cap = ncap;
    }
    chain->pipelines[chain->count] = pl;
    chain->ops[chain->count] = op;
    chain->count++;
    return 0;
}

static char *build_pipeline_label(const Pipeline *pl) {
    size_t total = 1;
    for (size_t i = 0; i < pl->cmd_count; i++) {
        if (i > 0) total += 3; /* " | " */
        for (size_t j = 0; j < pl->cmds[i].word_count; j++) {
            if (j > 0) total += 1;
            total += pl->cmds[i].words[j].len;
        }
    }
    char *buf = malloc(total);
    if (!buf) return NULL;
    char *p = buf;
    for (size_t i = 0; i < pl->cmd_count; i++) {
        if (i > 0) {
            memcpy(p, " | ", 3);
            p += 3;
        }
        for (size_t j = 0; j < pl->cmds[i].word_count; j++) {
            if (j > 0) *p++ = ' ';
            memcpy(p, pl->cmds[i].words[j].text, pl->cmds[i].words[j].len);
            p += pl->cmds[i].words[j].len;
        }
    }
    *p = '\0';
    return buf;
}

static bool is_redir_tok(TokenType t) {
    return t == TOK_REDIR_IN || t == TOK_REDIR_OUT || t == TOK_REDIR_APPEND ||
           t == TOK_REDIR_ERR || t == TOK_ERR_TO_OUT;
}

static int parse_simple_cmd(const TokenList *tokens, size_t *pos, SimpleCmd *out) {
    memset(out, 0, sizeof(*out));

    while (*pos < tokens->count) {
        const Token *t = &tokens->items[*pos];
        if (t->type == TOK_WORD) {
            if (cmd_add_word(out, t) != 0) goto oom;
            (*pos)++;
        } else if (is_redir_tok(t->type)) {
            if (t->type == TOK_ERR_TO_OUT) {
                if (cmd_add_redir(out, REDIR_ERR_TO_OUT, NULL) != 0) goto oom;
                (*pos)++;
            } else {
                RedirType rtype = REDIR_IN;
                if (t->type == TOK_REDIR_OUT) rtype = REDIR_OUT;
                else if (t->type == TOK_REDIR_APPEND) rtype = REDIR_APPEND;
                else if (t->type == TOK_REDIR_ERR) rtype = REDIR_ERR;

                (*pos)++;
                if (*pos >= tokens->count || tokens->items[*pos].type != TOK_WORD) {
                    fprintf(stderr, "lsh: syntax error: expected filename after redirection\n");
                    simple_cmd_free(out);
                    return -1;
                }
                if (cmd_add_redir(out, rtype, &tokens->items[*pos]) != 0) goto oom;
                (*pos)++;
            }
        } else {
            break;
        }
    }

    if (out->word_count == 0 && out->redir_count == 0) {
        fprintf(stderr, "lsh: syntax error: unexpected token\n");
        simple_cmd_free(out);
        return -1;
    }
    if (out->word_count == 0) {
        fprintf(stderr, "lsh: syntax error: missing command before redirection\n");
        simple_cmd_free(out);
        return -1;
    }
    return 0;

oom:
    fprintf(stderr, "lsh: out of memory in parser\n");
    simple_cmd_free(out);
    return -1;
}

static int parse_pipeline(const TokenList *tokens, size_t *pos, Pipeline *out) {
    memset(out, 0, sizeof(*out));

    while (1) {
        SimpleCmd cmd;
        if (parse_simple_cmd(tokens, pos, &cmd) != 0) {
            pipeline_free(out);
            return -1;
        }
        if (pipeline_add_cmd(out, cmd) != 0) {
            simple_cmd_free(&cmd);
            pipeline_free(out);
            fprintf(stderr, "lsh: out of memory in parser\n");
            return -1;
        }
        if (*pos < tokens->count && tokens->items[*pos].type == TOK_PIPE) {
            (*pos)++;
            if (*pos >= tokens->count) {
                fprintf(stderr, "lsh: syntax error: unexpected end of input after '|'\n");
                pipeline_free(out);
                return -1;
            }
            continue;
        }
        break;
    }

    out->raw_label = build_pipeline_label(out);
    return 0;
}

int parse_tokens(const TokenList *tokens, CmdChain *out) {
    memset(out, 0, sizeof(*out));
    if (tokens->count == 0) {
        return 0;
    }

    size_t pos = 0;
    while (pos < tokens->count) {
        Pipeline pl;
        if (parse_pipeline(tokens, &pos, &pl) != 0) {
            ast_free(out);
            return -1;
        }

        ChainOp op = CHAIN_NONE;
        if (pos < tokens->count) {
            TokenType sep = tokens->items[pos].type;
            if (sep == TOK_BG) {
                pl.is_background = true;
                op = CHAIN_SEMI;
                pos++;
            } else if (sep == TOK_SEMI) {
                op = CHAIN_SEMI;
                pos++;
            } else if (sep == TOK_AND) {
                op = CHAIN_AND;
                pos++;
                if (pos >= tokens->count) {
                    fprintf(stderr, "lsh: syntax error: expected command after '&&'\n");
                    pipeline_free(&pl);
                    ast_free(out);
                    return -1;
                }
            } else if (sep == TOK_OR) {
                op = CHAIN_OR;
                pos++;
                if (pos >= tokens->count) {
                    fprintf(stderr, "lsh: syntax error: expected command after '||'\n");
                    pipeline_free(&pl);
                    ast_free(out);
                    return -1;
                }
            } else {
                fprintf(stderr, "lsh: syntax error: unexpected operator\n");
                pipeline_free(&pl);
                ast_free(out);
                return -1;
            }
        }

        if (chain_add_pipeline(out, pl, op) != 0) {
            pipeline_free(&pl);
            ast_free(out);
            fprintf(stderr, "lsh: out of memory in parser\n");
            return -1;
        }
    }

    return 0;
}
