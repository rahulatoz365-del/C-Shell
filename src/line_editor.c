#include "line_editor.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include "builtins.h"

#define HISTORY_MAX 1000

static char *g_history[HISTORY_MAX];
static size_t g_hist_count = 0;
static size_t g_hist_start = 0; /* Circular buffer head */

static struct termios g_orig_termios;
static bool g_raw_active = false;
static bool g_atexit_registered = false;

static void restore_terminal(void) {
    if (g_raw_active) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_orig_termios);
        g_raw_active = false;
    }
}

static int enable_raw_mode(void) {
    if (!isatty(STDIN_FILENO)) {
        return -1;
    }
    if (tcgetattr(STDIN_FILENO, &g_orig_termios) == -1) {
        return -1;
    }
    if (!g_atexit_registered) {
        atexit(restore_terminal);
        g_atexit_registered = true;
    }

    struct termios raw = g_orig_termios;
    raw.c_iflag &= (tcflag_t)~(ICRNL | IXON);
    raw.c_lflag &= (tcflag_t)~(ECHO | ICANON | IEXTEN | ISIG);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;

    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) {
        return -1;
    }
    g_raw_active = true;
    return 0;
}

static const char *history_get(size_t logical_idx) {
    if (logical_idx >= g_hist_count) return NULL;
    return g_history[(g_hist_start + logical_idx) % HISTORY_MAX];
}

void history_add(const char *line) {
    if (!line) return;
    /* Skip blank/whitespace-only lines */
    const char *p = line;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '\0') return;

    /* Skip consecutive duplicates */
    if (g_hist_count > 0) {
        const char *last = history_get(g_hist_count - 1);
        if (last && strcmp(last, line) == 0) return;
    }

    char *copy = strdup(line);
    if (!copy) return;

    if (g_hist_count < HISTORY_MAX) {
        g_history[(g_hist_start + g_hist_count) % HISTORY_MAX] = copy;
        g_hist_count++;
    } else {
        free(g_history[g_hist_start]);
        g_history[g_hist_start] = copy;
        g_hist_start = (g_hist_start + 1) % HISTORY_MAX;
    }
}

void history_print(void) {
    for (size_t i = 0; i < g_hist_count; i++) {
        printf("%4zu  %s\n", i + 1, history_get(i));
    }
}

void history_free(void) {
    for (size_t i = 0; i < g_hist_count; i++) {
        size_t idx = (g_hist_start + i) % HISTORY_MAX;
        free(g_history[idx]);
        g_history[idx] = NULL;
    }
    g_hist_count = 0;
    g_hist_start = 0;
}

static void build_prompt(char *buf, size_t sz) {
    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        snprintf(buf, sz, "lsh> ");
        return;
    }
    const char *home = getenv("HOME");
    if (home && home[0] != '\0') {
        size_t hlen = strlen(home);
        if (strncmp(cwd, home, hlen) == 0 && (cwd[hlen] == '/' || cwd[hlen] == '\0')) {
            snprintf(buf, sz, "~%s> ", cwd + hlen);
            return;
        }
    }
    snprintf(buf, sz, "%s> ", cwd);
}

static void refresh_line(const char *prompt, const char *buf, size_t len, size_t cursor) {
    printf("\r\x1b[K%s", prompt);
    fwrite(buf, 1, len, stdout);
    if (cursor < len) {
        printf("\x1b[%zuD", len - cursor);
    }
    fflush(stdout);
}

typedef struct {
    char **items;
    size_t count;
    size_t cap;
} MatchList;

static void matches_push(MatchList *ml, const char *s) {
    for (size_t i = 0; i < ml->count; i++) {
        if (strcmp(ml->items[i], s) == 0) return;
    }
    if (ml->count >= ml->cap) {
        size_t ncap = ml->cap == 0 ? 16 : ml->cap * 2;
        char **tmp = realloc(ml->items, ncap * sizeof(char *));
        if (!tmp) return;
        ml->items = tmp;
        ml->cap = ncap;
    }
    char *dup = strdup(s);
    if (dup) {
        ml->items[ml->count++] = dup;
    }
}

static void matches_free(MatchList *ml) {
    for (size_t i = 0; i < ml->count; i++) {
        free(ml->items[i]);
    }
    free(ml->items);
    ml->items = NULL;
    ml->count = 0;
    ml->cap = 0;
}

static void collect_path_matches(const char *prefix, MatchList *ml) {
    const char *slash = strrchr(prefix, '/');
    char dir_path[PATH_MAX];
    const char *base_prefix = prefix;

    if (slash) {
        size_t dlen = (size_t)(slash - prefix) + 1;
        if (dlen >= sizeof(dir_path)) return;
        memcpy(dir_path, prefix, dlen);
        dir_path[dlen] = '\0';
        base_prefix = slash + 1;
    } else {
        snprintf(dir_path, sizeof(dir_path), ".");
    }

    DIR *d = opendir(dir_path);
    if (!d) return;

    size_t plen = strlen(base_prefix);
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' && base_prefix[0] != '.') continue;
        if (strncmp(ent->d_name, base_prefix, plen) == 0) {
            char full[PATH_MAX + 260];
            int n = slash
                ? snprintf(full, sizeof(full), "%s%s", dir_path, ent->d_name)
                : snprintf(full, sizeof(full), "%s", ent->d_name);
            if (n < 0 || (size_t)n >= sizeof(full)) continue;
            struct stat st;
            if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
                size_t flen = strlen(full);
                if (flen + 2 < sizeof(full)) {
                    full[flen] = '/';
                    full[flen + 1] = '\0';
                }
            }
            matches_push(ml, full);
        }
    }
    closedir(d);
}

static void collect_command_matches(const char *prefix, MatchList *ml) {
    size_t plen = strlen(prefix);
    size_t bcount = 0;
    const char *const *blist = builtin_list(&bcount);
    for (size_t i = 0; i < bcount; i++) {
        if (strncmp(blist[i], prefix, plen) == 0) {
            matches_push(ml, blist[i]);
        }
    }

    const char *path_env = getenv("PATH");
    if (!path_env) return;
    char *path_copy = strdup(path_env);
    if (!path_copy) return;

    char *saveptr = NULL;
    char *dir = strtok_r(path_copy, ":", &saveptr);
    while (dir) {
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                if (strncmp(ent->d_name, prefix, plen) == 0) {
                    char full[PATH_MAX + 260];
                    int n = snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
                    if (n < 0 || (size_t)n >= sizeof(full)) continue;
                    if (access(full, X_OK) == 0) {
                        matches_push(ml, ent->d_name);
                    }
                }
            }
            closedir(d);
        }
        dir = strtok_r(NULL, ":", &saveptr);
    }
    free(path_copy);
}

static void handle_tab(const char *prompt, char **buf_ptr, size_t *len, size_t *cap, size_t *cursor) {
    char *buf = *buf_ptr;
    size_t word_start = *cursor;
    while (word_start > 0 && !isspace((unsigned char)buf[word_start - 1])) {
        word_start--;
    }
    size_t word_len = *cursor - word_start;
    char *prefix = malloc(word_len + 1);
    if (!prefix) return;
    memcpy(prefix, buf + word_start, word_len);
    prefix[word_len] = '\0';

    /* Determine if this is the first token on the line */
    bool is_first = true;
    for (size_t i = 0; i < word_start; i++) {
        if (!isspace((unsigned char)buf[i])) {
            is_first = false;
            break;
        }
    }

    MatchList ml = {NULL, 0, 0};
    if (is_first && strchr(prefix, '/') == NULL) {
        collect_command_matches(prefix, &ml);
    } else {
        collect_path_matches(prefix, &ml);
    }

    if (ml.count == 0) {
        free(prefix);
        return;
    }

    /* Compute longest common prefix across all matches */
    size_t lcp = strlen(ml.items[0]);
    for (size_t i = 1; i < ml.count; i++) {
        size_t j = 0;
        while (j < lcp && ml.items[i][j] == ml.items[0][j]) j++;
        lcp = j;
    }

    if (lcp > word_len) {
        size_t add = lcp - word_len;
        if (*len + add + 2 >= *cap) {
            size_t ncap = (*cap + add + 32) * 2;
            char *tmp = realloc(buf, ncap);
            if (tmp) {
                buf = tmp;
                *buf_ptr = buf;
                *cap = ncap;
            }
        }
        if (*len + add + 2 < *cap) {
            memmove(buf + *cursor + add, buf + *cursor, *len - *cursor + 1);
            memcpy(buf + *cursor, ml.items[0] + word_len, add);
            *len += add;
            *cursor += add;
            /* Add trailing space if single non-directory match */
            if (ml.count == 1 && ml.items[0][lcp - 1] != '/') {
                memmove(buf + *cursor + 1, buf + *cursor, *len - *cursor + 1);
                buf[*cursor] = ' ';
                (*len)++;
                (*cursor)++;
            }
        }
    } else if (ml.count > 1) {
        printf("\r\n");
        for (size_t i = 0; i < ml.count; i++) {
            printf("%s  ", ml.items[i]);
        }
        printf("\r\n");
    }

    refresh_line(prompt, *buf_ptr, *len, *cursor);
    matches_free(&ml);
    free(prefix);
}

static char *read_line_raw(void) {
    char prompt[PATH_MAX + 8];
    build_prompt(prompt, sizeof(prompt));

    if (enable_raw_mode() != 0) {
        /* Fallback to cooked mode if termios fails */
        printf("%s", prompt);
        fflush(stdout);
        char *line = NULL;
        size_t cap = 0;
        ssize_t n = getline(&line, &cap, stdin);
        if (n == -1) {
            free(line);
            return NULL;
        }
        if (n > 0 && line[n - 1] == '\n') line[n - 1] = '\0';
        return line;
    }

    size_t cap = 128;
    size_t len = 0;
    size_t cursor = 0;
    char *buf = malloc(cap);
    if (!buf) {
        restore_terminal();
        return NULL;
    }
    buf[0] = '\0';

    size_t hist_pos = g_hist_count;
    refresh_line(prompt, buf, len, cursor);

    while (1) {
        unsigned char c = 0;
        ssize_t r = read(STDIN_FILENO, &c, 1);
        if (r <= 0) {
            if (r == -1 && errno == EINTR) continue;
            restore_terminal();
            free(buf);
            return NULL;
        }

        if (c == '\r' || c == '\n') {
            printf("\r\n");
            fflush(stdout);
            restore_terminal();
            return buf;
        } else if (c == 3) { /* Ctrl+C */
            printf("^C\r\n");
            len = 0;
            cursor = 0;
            buf[0] = '\0';
            hist_pos = g_hist_count;
            refresh_line(prompt, buf, len, cursor);
        } else if (c == 4) { /* Ctrl+D */
            if (len == 0) {
                printf("\r\n");
                fflush(stdout);
                restore_terminal();
                free(buf);
                return NULL;
            }
        } else if (c == 1) { /* Ctrl+A */
            cursor = 0;
            refresh_line(prompt, buf, len, cursor);
        } else if (c == 5) { /* Ctrl+E */
            cursor = len;
            refresh_line(prompt, buf, len, cursor);
        } else if (c == 12) { /* Ctrl+L */
            printf("\x1b[2J\x1b[H");
            refresh_line(prompt, buf, len, cursor);
        } else if (c == '\t') {
            handle_tab(prompt, &buf, &len, &cap, &cursor);
        } else if (c == 127 || c == 8) { /* Backspace */
            if (cursor > 0) {
                memmove(buf + cursor - 1, buf + cursor, len - cursor + 1);
                cursor--;
                len--;
                refresh_line(prompt, buf, len, cursor);
            }
        } else if (c == 27) { /* Escape sequence */
            unsigned char seq[3] = {0, 0, 0};
            if (read(STDIN_FILENO, &seq[0], 1) != 1) continue;
            if (read(STDIN_FILENO, &seq[1], 1) != 1) continue;
            if (seq[0] == '[') {
                if (seq[1] == 'A') { /* Up */
                    if (hist_pos > 0) {
                        hist_pos--;
                        const char *h = history_get(hist_pos);
                        if (h) {
                            size_t hlen = strlen(h);
                            if (hlen + 1 >= cap) {
                                cap = hlen + 64;
                                char *tmp = realloc(buf, cap);
                                if (tmp) buf = tmp;
                            }
                            if (hlen + 1 < cap) {
                                memcpy(buf, h, hlen + 1);
                                len = hlen;
                                cursor = hlen;
                                refresh_line(prompt, buf, len, cursor);
                            }
                        }
                    }
                } else if (seq[1] == 'B') { /* Down */
                    if (hist_pos < g_hist_count) {
                        hist_pos++;
                        if (hist_pos == g_hist_count) {
                            len = 0;
                            cursor = 0;
                            buf[0] = '\0';
                        } else {
                            const char *h = history_get(hist_pos);
                            if (h) {
                                size_t hlen = strlen(h);
                                if (hlen + 1 >= cap) {
                                    cap = hlen + 64;
                                    char *tmp = realloc(buf, cap);
                                    if (tmp) buf = tmp;
                                }
                                if (hlen + 1 < cap) {
                                    memcpy(buf, h, hlen + 1);
                                    len = hlen;
                                    cursor = hlen;
                                }
                            }
                        }
                        refresh_line(prompt, buf, len, cursor);
                    }
                } else if (seq[1] == 'C') { /* Right */
                    if (cursor < len) {
                        cursor++;
                        refresh_line(prompt, buf, len, cursor);
                    }
                } else if (seq[1] == 'D') { /* Left */
                    if (cursor > 0) {
                        cursor--;
                        refresh_line(prompt, buf, len, cursor);
                    }
                } else if (seq[1] == '3') { /* Delete key: ESC [ 3 ~ */
                    if (read(STDIN_FILENO, &seq[2], 1) == 1 && seq[2] == '~') {
                        if (cursor < len) {
                            memmove(buf + cursor, buf + cursor + 1, len - cursor);
                            len--;
                            refresh_line(prompt, buf, len, cursor);
                        }
                    }
                }
            }
        } else if (isprint(c)) {
            if (len + 2 >= cap) {
                cap *= 2;
                char *tmp = realloc(buf, cap);
                if (!tmp) continue;
                buf = tmp;
            }
            memmove(buf + cursor + 1, buf + cursor, len - cursor + 1);
            buf[cursor] = (char)c;
            len++;
            cursor++;
            refresh_line(prompt, buf, len, cursor);
        }
    }
}

char *line_editor_readline(FILE *stream, bool interactive) {
    if (interactive && stream == stdin && isatty(STDIN_FILENO)) {
        return read_line_raw();
    }

    char *line = NULL;
    size_t cap = 0;
    ssize_t n = getline(&line, &cap, stream);
    if (n == -1) {
        free(line);
        return NULL;
    }
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
        line[--n] = '\0';
    }
    return line;
}
