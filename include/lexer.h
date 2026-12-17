#ifndef LSH_LEXER_H
#define LSH_LEXER_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    TOK_WORD,
    TOK_PIPE,         /* |    */
    TOK_REDIR_IN,     /* <    */
    TOK_REDIR_OUT,    /* >    */
    TOK_REDIR_APPEND, /* >>   */
    TOK_REDIR_ERR,    /* 2>   */
    TOK_ERR_TO_OUT,   /* 2>&1 */
    TOK_BG,           /* &    */
    TOK_SEMI,         /* ;    */
    TOK_AND,          /* &&   */
    TOK_OR            /* ||   */
} TokenType;

/* Per-character quote mask values for TOK_WORD */
#define QMASK_UNQUOTED 0u
#define QMASK_SINGLE   1u
#define QMASK_DOUBLE   2u
#define QMASK_ESCAPED  3u

typedef struct {
    TokenType type;
    char *text;      /* NUL-terminated string (always allocated for TOK_WORD) */
    uint8_t *qmask;  /* Parallel quote mask of strlen(text) bytes (for TOK_WORD) */
    size_t len;
} Token;

typedef struct {
    Token *items;
    size_t count;
    size_t capacity;
} TokenList;

/* Returns 0 on success, -1 on syntax error (message printed to stderr). */
int lex_line(const char *line, TokenList *out);
void token_list_free(TokenList *list);

#endif /* LSH_LEXER_H */
