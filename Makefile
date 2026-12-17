CC      := gcc
CFLAGS  := -Wall -Wextra -Werror -Wpedantic -std=c11 -D_POSIX_C_SOURCE=200809L -Iinclude
DBGFLAGS := $(CFLAGS) -g -O0 -fsanitize=address,undefined

SRCS    := src/main.c src/lexer.c src/parser.c src/expand.c src/exec.c \
           src/builtins.c src/jobs.c src/line_editor.c
HDRS    := include/shell.h include/lexer.h include/parser.h include/expand.h \
           include/exec.h include/builtins.h include/jobs.h include/line_editor.h
OBJS    := $(SRCS:.c=.o)

.PHONY: all debug test eval clean

all: lsh

lsh: $(OBJS)
	$(CC) $(CFLAGS) -O2 -o $@ $(OBJS)

%.o: %.c $(HDRS)
	$(CC) $(CFLAGS) -O2 -c $< -o $@

debug: lsh_debug

lsh_debug: $(SRCS) $(HDRS)
	$(CC) $(DBGFLAGS) -o $@ $(SRCS)

test: lsh_debug
	bash $(CURDIR)/tests/test_shell.sh $(CURDIR)/lsh_debug

eval: lsh lsh_debug
	bash $(CURDIR)/tests/eval_report.sh

clean:
	rm -f $(OBJS) lsh lsh_debug
