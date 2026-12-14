#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <errno.h>

// #define LSH_BUFFER_SIZE 1200
#define LSH_TOK_BUFF 70
#define LSH_TOK_DELIM " \t\r\n\a"

// Function Declarations 
int lsh_cd(char **args);
int lsh_help(char **args);
int lsh_exit(char **args);

// List of builtin commands
char *builtin_str[] = {
    "cd", "help" , "exit"
};

int (*builtin_func[])(char **) = {
    &lsh_cd , &lsh_help , &lsh_exit 
};

int lsh_num_builtins(void){
    return sizeof(builtin_str)/sizeof(char *);
}

// BuiltIn Function Implementations 
int lsh_cd(char **args){
    if (args[1] == NULL) {
        char *home = getenv("HOME");
        if (home == NULL) {
            fprintf(stderr, "lsh: cd: HOME not set\n");
        } else if (chdir(home) != 0) {
            perror("lsh");
        }
    } else if (args[2] != NULL) {
        fprintf(stderr, "lsh: cd: too many arguments\n");
    } else if (chdir(args[1]) != 0) {
        perror("lsh");
    }
    return 1;
}

int lsh_help(char **args){
    (void)args;
    printf("Rahul Singh's LSH\n");
    printf("Type program names and arguments and hit enter.\n");
    printf("The following are builtin commands:\n");
    for (int i = 0; i < lsh_num_builtins(); i++) {
        printf(" %s\n", builtin_str[i]);
    }
    printf("Use the man command for information on other programs.\n");
    return 1;
}

int lsh_exit(char **args){
    (void)args;
    return 0;
}

char *lsh_readLine(void){
    /*
    int buffSize = LSH_BUFFER_SIZE;
    int position = 0;
    char *buffer = malloc(sizeof(char) * buffSize);
    int c;
    if(!buffer){
        fprintf(stderr,"lsh: Failed to allocate space\n");
        exit(EXIT_FAILURE);
    }
    while(1){
        c = getchar();
        if(c == EOF||c == '\n'){
            buffer[position] = '\0';
            return buffer;
        }
        else{
            buffer[position] = c;
        }
        position++;
        if(position >= buffSize){
            buffSize += LSH_BUFFER_SIZE;
            buffer = realloc(buffer, buffSize);
            if(!buffer){
                fprintf(stderr,"lsh: Failed to allocate space\n");
                exit(EXIT_FAILURE);
            }
        }
    }
    This is the core implementation of how the read line wrks but since to ease our work we will be using getline() that does all these manual work automatically 
    */
    char *line = NULL;
    size_t bufferSize = 0;
    ssize_t nread = getline(&line, &bufferSize, stdin);
    if (nread == -1) {
        free(line);
        if (feof(stdin)) {
            return NULL;
        } else {
            perror("lsh: Failed to read line");
            exit(EXIT_FAILURE);
        }
    }
    return line;
}

char **lsh_split_line(char *line){
    size_t position = 0;
    size_t bufferSize = LSH_TOK_BUFF;
    char **tokens = malloc(bufferSize * sizeof(char *));
    char *token;
    if (!tokens) {
        fprintf(stderr, "lsh: Cannot allocate Tokenizer Array.\n");
        exit(EXIT_FAILURE);
    }
    token = strtok(line, LSH_TOK_DELIM);
    while (token != NULL) {
        tokens[position] = token;
        position++;
        if (position >= bufferSize) {
            bufferSize += bufferSize;
            char **tmp = realloc(tokens, bufferSize * sizeof(char *));
            if (!tmp) {
                free(tokens);
                fprintf(stderr, "lsh: Cannot allocate Tokenizer Array\n");
                exit(EXIT_FAILURE);
            }
            tokens = tmp;
        }
        token = strtok(NULL, LSH_TOK_DELIM);
    }
    tokens[position] = NULL;
    return tokens;
}

int lsh_launch(char **args){
    pid_t pid, wpid;
    int status = 0;
    pid = fork();
    if (pid == 0) {
        // Child Process
        if (execvp(args[0], args) == -1) {
            perror("lsh");
        }
        _exit(127);
    } else if (pid < 0) {
        perror("lsh: Couldnt Fork");
    } else {
        while (1) {
            wpid = waitpid(pid, &status, 0);
            if (wpid == -1) {
                if (errno == EINTR) {
                    continue;
                } else {
                    perror("lsh: waitpid");
                    break;
                }
            }
            if (WIFEXITED(status) || WIFSIGNALED(status)) {
                break;
            }
        }
    }
    return 1;
}

int lsh_execute(char **args){
    if(args[0] == NULL){
        return 1;
    }
    for(int i = 0; i < lsh_num_builtins(); i++){
        if(strcmp(args[0], builtin_str[i]) == 0){
            return (*builtin_func[i])(args);
        }
    }
    return lsh_launch(args);
}

void lsh_loop(void){
    char *line;
    char **args;
    int status;
    do {
        printf("> ");
        fflush(stdout);
        line = lsh_readLine();
        if (line == NULL) {
            if (isatty(STDIN_FILENO)) {
                printf("\n");
            }
            break;
        }
        args = lsh_split_line(line);
        status = lsh_execute(args);
        free(line);
        free(args);
    } while (status);
}

int main(void) {
    // Loop until the user enters "exit"
    lsh_loop();
    return EXIT_SUCCESS;
}#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <errno.h>

// #define LSH_BUFFER_SIZE 1200
#define LSH_TOK_BUFF 70
#define LSH_TOK_DELIM " \t\r\n\a"

// Function Declarations 
int lsh_cd(char **args);
int lsh_help(char **args);
int lsh_exit(char **args);

// List of builtin commands
char *builtin_str[] = {
    "cd", "help" , "exit"
};

int (*builtin_func[])(char **) = {
    &lsh_cd , &lsh_help , &lsh_exit 
};

int lsh_num_builtins(void){
    return sizeof(builtin_str)/sizeof(char *);
}

// BuiltIn Function Implementations 
int lsh_cd(char **args){
    if (args[1] == NULL) {
        char *home = getenv("HOME");
        if (home == NULL) {
            fprintf(stderr, "lsh: cd: HOME not set\n");
        } else if (chdir(home) != 0) {
            perror("lsh");
        }
    } else if (args[2] != NULL) {
        fprintf(stderr, "lsh: cd: too many arguments\n");
    } else if (chdir(args[1]) != 0) {
        perror("lsh");
    }
    return 1;
}

int lsh_help(char **args){
    (void)args;
    printf("Rahul Singh's LSH\n");
    printf("Type program names and arguments and hit enter.\n");
    printf("The following are builtin commands:\n");
    for (int i = 0; i < lsh_num_builtins(); i++) {
        printf(" %s\n", builtin_str[i]);
    }
    printf("Use the man command for information on other programs.\n");
    return 1;
}

int lsh_exit(char **args){
    (void)args;
    return 0;
}

char *lsh_readLine(void){
    /*
    int buffSize = LSH_BUFFER_SIZE;
    int position = 0;
    char *buffer = malloc(sizeof(char) * buffSize);
    int c;
    if(!buffer){
        fprintf(stderr,"lsh: Failed to allocate space\n");
        exit(EXIT_FAILURE);
    }
    while(1){
        c = getchar();
        if(c == EOF||c == '\n'){
            buffer[position] = '\0';
            return buffer;
        }
        else{
            buffer[position] = c;
        }
        position++;
        if(position >= buffSize){
            buffSize += LSH_BUFFER_SIZE;
            buffer = realloc(buffer, buffSize);
            if(!buffer){
                fprintf(stderr,"lsh: Failed to allocate space\n");
                exit(EXIT_FAILURE);
            }
        }
    }
    This is the core implementation of how the read line wrks but since to ease our work we will be using getline() that does all these manual work automatically 
    */
    char *line = NULL;
    size_t bufferSize = 0;
    ssize_t nread = getline(&line, &bufferSize, stdin);
    if (nread == -1) {
        free(line);
        if (feof(stdin)) {
            return NULL;
        } else {
            perror("lsh: Failed to read line");
            exit(EXIT_FAILURE);
        }
    }
    return line;
}

char **lsh_split_line(char *line){
    size_t position = 0;
    size_t bufferSize = LSH_TOK_BUFF;
    char **tokens = malloc(bufferSize * sizeof(char *));
    char *token;
    if (!tokens) {
        fprintf(stderr, "lsh: Cannot allocate Tokenizer Array.\n");
        exit(EXIT_FAILURE);
    }
    token = strtok(line, LSH_TOK_DELIM);
    while (token != NULL) {
        tokens[position] = token;
        position++;
        if (position >= bufferSize) {
            bufferSize += bufferSize;
            char **tmp = realloc(tokens, bufferSize * sizeof(char *));
            if (!tmp) {
                free(tokens);
                fprintf(stderr, "lsh: Cannot allocate Tokenizer Array\n");
                exit(EXIT_FAILURE);
            }
            tokens = tmp;
        }
        token = strtok(NULL, LSH_TOK_DELIM);
    }
    tokens[position] = NULL;
    return tokens;
}

int lsh_launch(char **args){
    pid_t pid, wpid;
    int status = 0;
    pid = fork();
    if (pid == 0) {
        // Child Process
        if (execvp(args[0], args) == -1) {
            perror("lsh");
        }
        _exit(127);
    } else if (pid < 0) {
        perror("lsh: Couldnt Fork");
    } else {
        while (1) {
            wpid = waitpid(pid, &status, 0);
            if (wpid == -1) {
                if (errno == EINTR) {
                    continue;
                } else {
                    perror("lsh: waitpid");
                    break;
                }
            }
            if (WIFEXITED(status) || WIFSIGNALED(status)) {
                break;
            }
        }
    }
    return 1;
}

int lsh_execute(char **args){
    if(args[0] == NULL){
        return 1;
    }
    for(int i = 0; i < lsh_num_builtins(); i++){
        if(strcmp(args[0], builtin_str[i]) == 0){
            return (*builtin_func[i])(args);
        }
    }
    return lsh_launch(args);
}

void lsh_loop(void){
    char *line;
    char **args;
    int status;
    do {
        printf("> ");
        fflush(stdout);
        line = lsh_readLine();
        if (line == NULL) {
            if (isatty(STDIN_FILENO)) {
                printf("\n");
            }
            break;
        }
        args = lsh_split_line(line);
        status = lsh_execute(args);
        free(line);
        free(args);
    } while (status);
}

int main(void) {
    // Loop until the user enters "exit"
    lsh_loop();
    return EXIT_SUCCESS;
}