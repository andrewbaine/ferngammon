/* Isolate signal-handler regression tests from the invoking shell. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("cannot isolate signal test\n", stderr);
        return 2;
    }
    if (setsid() < 0) {
        /* A process-group leader cannot start a session, and a shell
         * that gives each command its own group makes us one. A child
         * is never a leader: it takes the session, and we stay behind
         * only to pass on its status. */
        pid_t child = fork();
        if (child < 0) {
            perror("fork");
            return 2;
        }
        if (child > 0) {
            int status;
            while (waitpid(child, &status, 0) < 0) {
                /* Interrupted: the child is still running. */
            }
            if (WIFSIGNALED(status)) {
                return 128 + WTERMSIG(status);
            }
            return WEXITSTATUS(status);
        }
        if (setsid() < 0) {
            fputs("cannot isolate signal test\n", stderr);
            return 2;
        }
    }
    execvp(argv[1], argv + 1);
    perror(argv[1]);
    return 2;
}
