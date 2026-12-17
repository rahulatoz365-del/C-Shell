#ifndef LSH_PARSER_H
#define LSH_PARSER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lexer.h"

typedef enum {
    REDIR_IN,
    REDIR_OUT,
    REDIR_APPEND,
    REDIR_ERR,
    REDIR_ERR_TO_OUT
} RedirType;

typedef struct {
    char *text;
    uint8_t *qmask;
    size_t len;
} Word;

typedef struct {
    RedirType type;
    Word target; /* Empty for REDIR_ERR_TO_OUT */
} Redir;

typedef struct {
    Word *words;
    size_t word_count;
    size_t word_cap;

    Redir *redirs;
    size_t redir_count;
    size_t redir_cap;
} SimpleCmd;

typedef struct {
    SimpleCmd *cmds;
    size_t cmd_count;
    size_t cmd_cap;
    bool is_background;
    char *raw_label; /* Human-readable label for job table */
} Pipeline;

typedef enum {
    CHAIN_NONE,
    CHAIN_SEMI,
    CHAIN_AND,
    CHAIN_OR
} ChainOp;

typedef struct {
    Pipeline *pipelines;
    ChainOp *ops; /* ops[i] connects pipelines[i] to pipelines[i+1] */
    size_t count;
    size_t cap;
} CmdChain;

/* Returns 0 on success, -1 on syntax error (message printed to stderr). */
int parse_tokens(const TokenList *tokens, CmdChain *out);
void ast_free(CmdChain *chain);

#endif /* LSH_PARSER_H */
