# LSH — Modular POSIX Unix Shell in C

<p>
  <img src="https://img.shields.io/badge/Language-C11%2FPOSIX-00599C?style=flat-square&logo=c&logoColor=white" alt="Language" />
  <img src="https://img.shields.io/badge/Platform-Linux%20%7C%20macOS%20%7C%20WSL-FCC624?style=flat-square&logo=linux&logoColor=black" alt="Platform" />
  <img src="https://img.shields.io/badge/Compiler-GCC%20%7C%20Clang-success?style=flat-square" alt="Compiler" />
  <img src="https://img.shields.io/badge/Sanitizers-ASan%20%2B%20UBSan-brightgreen?style=flat-square" alt="Sanitizers" />
</p>

**LSH (Lightweight Shell)** is a modular, POSIX-compliant Unix shell written in strict C11 with zero external dependencies (no GNU Readline). Built to demonstrate real operating systems and compiler fundamentals, it implements a finite-state lexer, recursive-descent AST parser, variable and wildcard expansion, multi-stage pipelines, file descriptor redirection, POSIX signal handling, process-group job control, a raw-mode `termios` line editor with history and `Tab` completion, and an automated ASan/UBSan safety test suite.

## Architecture & Execution Pipeline

Every command line flows through five decoupled stages:

1. **Line Input (`src/line_editor.c`)**: Activates raw terminal mode (`<termios.h>`) with `atexit()` restoration when `stdin` is a TTY (`isatty(STDIN_FILENO)`), handling dynamic `cwd> ` prompts, arrow-key editing, circular command history, and `Tab` completion. Automatically falls back to `getline()` for piped input and scripts.
2. **FSM Lexer (`src/lexer.c`)**: Scans raw input character-by-character across `NORMAL`, `IN_SINGLE_QUOTE`, `IN_DOUBLE_QUOTE`, and `ESCAPED` states, emitting typed operator tokens (`|`, `<`, `>`, `>>`, `2>`, `2>&1`, `&`, `;`, `&&`, `||`) and words with a parallel per-character quote mask (`qmask`).
3. **Recursive-Descent Parser (`src/parser.c`)**: Builds an execution AST (`CmdChain` -> `Pipeline` -> `SimpleCmd` + `Redir[]`), validating syntax errors (unclosed quotes, leading/trailing pipes, missing redirection targets) cleanly with zero memory leaks.
4. **Expansion (`src/expand.c`)**: Expands `~`, `$?`, `$$`, `$VAR`, `${VAR}` (suppressed inside single quotes via `qmask`), and unquoted `*`/`?` wildcards using POSIX `<glob.h>`.
5. **Executor & Job Control (`src/exec.c`, `src/jobs.c`, `src/builtins.c`)**: Runs standalone foreground built-ins in-process (saving/restoring FDs on redirection), forks `N`-stage pipelines with strict FD closing, manages process groups (`setpgid`) and foreground terminal ownership (`tcsetpgrp`), and reaps background jobs via an async-signal-safe `SIGCHLD` flag.

## Core OS Concepts Under the Hood

### 1. Multi-Stage Pipelines & File Descriptor Hygiene
For an `N`-command pipeline (`cmd1 | cmd2 | ... | cmdN`), `execute_pipeline()` allocates `N - 1` kernel pipes (`pipe()`), forks all `N` children before waiting, wires `STDIN_FILENO` and `STDOUT_FILENO` via `dup2()`, and closes every unused pipe descriptor in both parent and child. Strict FD closing guarantees downstream stages receive `EOF` immediately and prevents hung pipelines or descriptor exhaustion.

### 2. Redirections & Built-in State Preservation
Redirections (`<`, `>`, `>>`, `2>`, `2>&1`) are applied left-to-right using `open()` (`O_RDONLY`, `O_WRONLY | O_CREAT | O_TRUNC`, `O_APPEND`, mode `0644`) and `dup2()`. Built-ins like `cd`, `export`, `unset`, and `exit` must execute in the parent shell process so state mutations persist; when a standalone built-in is redirected (e.g., `help > out.txt`), `exec.c` duplicates and restores standard FDs afterward.

### 3. Signals, Process Groups & Zombie Prevention
- **Signal Discipline**: Configured strictly with `sigaction()` (never deprecated `signal()`). The interactive shell ignores `SIGINT`, `SIGTSTP`, `SIGTTIN`, and `SIGTTOU`, while forked children restore `SIG_DFL` before `execvp()`.
- **Async-Signal-Safe Reaping**: The `SIGCHLD` handler only sets `volatile sig_atomic_t g_sigchld_flag = 1;` (no `printf` or `malloc` inside signal context). The main loop safely reaps finished background children using non-blocking `waitpid(-1, &status, WNOHANG | WUNTRACED)`.
- **Process Groups**: Each pipeline gets its own process group (`setpgid`) and foreground terminal ownership (`tcsetpgrp`), enabling `jobs`, `fg`, and `bg`.

### 4. Raw-Mode Terminal I/O Without Readline
When attached to an interactive TTY, `line_editor.c` disables canonical buffering and echo (`ICANON`, `ECHO`, `ISIG`) to process ANSI escape sequences (`\x1b[A/B/C/D`), `Ctrl+A`/`E`/`L`/`C`/`D`, a 1000-entry circular history buffer, and `Tab` completion across built-ins, `$PATH` executables (`opendir`/`readdir` + `access(..., X_OK)`), and local filesystem paths. An `atexit()` hook ensures the terminal is always restored.

## Project Structure & Module Reference

| File | Responsibility |
| :--- | :--- |
| `src/main.c` | Entry point, interactive REPL loop, script execution (`./lsh script.sh`), and `~/.lshrc` startup sourcing. |
| `src/lexer.c` | Quote-aware FSM tokenizer with per-character quote masks (`QMASK_*`) and operator splitting. |
| `src/parser.c` | Recursive-descent parser building `CmdChain`, `Pipeline`, `SimpleCmd`, and `Redir` AST nodes. |
| `src/expand.c` | Tilde (`~`), environment/special variable (`$VAR`, `${VAR}`, `$?`, `$$`), and POSIX `glob()` expansion. |
| `src/exec.c` | Left-to-right I/O redirection, `N`-stage pipeline orchestration, `&&`/`\|\|` /`;` short-circuiting, and exit-code tracking. |
| `src/builtins.c` | 10 built-ins: `cd` (`HOME`, `-`, `PWD`/`OLDPWD`), `help`, `exit [code]`, `export`, `unset`, `history`, `jobs`, `fg`, `bg`, `time`. |
| `src/jobs.c` | `sigaction()` setup, async-signal-safe `SIGCHLD` reaping, process groups, and job table (`jobs`/`fg`/`bg`). |
| `src/line_editor.c` | TTY-guarded `<termios.h>` raw-mode editor, 1000-entry circular history, and `$PATH`/filesystem `Tab` completion. |
| `include/*.h` | Public module interfaces and shared `ShellState` definitions. |
| `tests/test_shell.sh` | 47 automated safety-proof & regression tests run under ASan/UBSan and `timeout`. |
| `tests/eval_report.sh` | 5-gate evaluation suite: strict compile, 47 tests, 50-pipeline FD leak stress test, zombie audit, and latency benchmark. |

## Getting Started

### Prerequisites
- Linux, macOS, or Windows Subsystem for Linux (**WSL Ubuntu**).
- `gcc` or `clang` and `make`.

### Compile, Test & Run

```bash
# 1. Clone the repository
git clone [https://github.com/rahulatoz365-del/C-Shell.git](https://github.com/rahulatoz365-del/C-Shell.git)
cd C-Shell

# 2. Build optimized release binary (./lsh)
make

# 3. Build AddressSanitizer + UndefinedBehaviorSanitizer binary (./lsh_debug)
make debug

# 4. Run the 47-case ASan/UBSan safety-proof test suite
make test

# 5. Run the full 5-gate evaluation report
make eval

# 6. Start the interactive shell (or run a script)
./lsh
./lsh path/to/script.sh
```

*(Compiled with `-Wall -Wextra -Werror -Wpedantic -std=c11 -D_POSIX_C_SOURCE=200809L`.)*

## Usage & Interactive Session

```text
$ ./lsh
~/projects/C-Shell> export GREETING="hello from lsh"
~/projects/C-Shell> echo "$GREETING" | tr a-z A-Z
HELLO FROM LSH
~/projects/C-Shell> echo '$GREETING'
$GREETING
~/projects/C-Shell> printf "b\na\nb\n" | sort | uniq -c | wc -l
2
~/projects/C-Shell> false || echo "recovered (prev exit: $?)"
recovered (prev exit: 1)
~/projects/C-Shell> time ls src/*.c > /dev/null

real    0.0018s
user    0.0007s
sys     0.0009s
maxrss  2432 KB
~/projects/C-Shell> sleep 2 &
[1] 48210
~/projects/C-Shell> jobs
[1] Running                 sleep 2 (pgid 48210)
~/projects/C-Shell> exit 0
$
```

## Safety & Evaluation Summary

Verified via `make eval` on GCC 12.2:
- **Zero Compiler Warnings**: Clean build under `-Wall -Wextra -Werror -Wpedantic -std=c11`.
- **47/47 Tests Passing under ASan + UBSan**: `detect_leaks=1:halt_on_error=1`, zero memory leaks, zero undefined behavior, zero hangs.
- **Zero File Descriptor Leaks**: 4 open FDs remaining after 50 consecutive 3-stage pipelines.
- **Zero Zombie Processes**: Rapid background job bursts reaped cleanly via `SIGCHLD` + `WNOHANG`.

## Acknowledgments

- **Author**: Rahul Singh
- **Initial Inspiration**: Originally started from Stephen Brennan's [*Tutorial - Write a Shell in C*](https://brennan.io/2015/01/16/write-a-shell-in-c/), then expanded into a full modular POSIX shell.
