#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))
#define LINE_SIZE 256

int process_command(char *line, int64_t *balance)
{
    if (strcmp(line, "TOTAL") == 0)
    {
        printf("Current balance: %lld\n", (long long)*balance);
        return 0;
    }
    if (strcmp(line, "QUIT") == 0)
        return 1;

    char command[16], extra;
    long amount;
    if (sscanf(line, "%15s %ld %c", command, &amount, &extra) != 2 || amount < 0 || amount > 1000000)
    {
        fprintf(stderr, "Expected ADD amount, SUB amount, TOTAL or QUIT\n");
        return 0;
    }
    if (strcmp(command, "ADD") == 0)
    {
        if (*balance + amount > 1000000000LL)
            fprintf(stderr, "Balance limit exceeded\n");
        else
            *balance += amount;
    }
    else if (strcmp(command, "SUB") == 0)
    {
        if (*balance - amount < -1000000000LL)
            fprintf(stderr, "Balance limit exceeded\n");
        else
            *balance -= amount;
    }
    else
        fprintf(stderr, "Unknown command: %s\n", command);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2)
    {
        fprintf(stderr, "Usage: %s idle_seconds\n", argv[0]);
        return EXIT_FAILURE;
    }
    char *end;
    errno = 0;
    long seconds = strtol(argv[1], &end, 10);
    if (errno || end == argv[1] || *end != '\0' || seconds < 1 || seconds > 60)
    {
        fprintf(stderr, "Idle time must be between 1 and 60 seconds\n");
        return EXIT_FAILURE;
    }
    int old_flags = fcntl(STDIN_FILENO, F_GETFL);
    if (old_flags == -1 || fcntl(STDIN_FILENO, F_SETFL, old_flags | O_NONBLOCK) == -1)
        ERR("fcntl");
    struct pollfd pfd = {STDIN_FILENO, POLLIN, 0};
    char line[LINE_SIZE], chunk[128];
    size_t used = 0;
    int64_t balance = 0;
    int finished = 0;
    puts("Commands: ADD n, SUB n, TOTAL, QUIT");
    fflush(stdout);

    while (!finished)
    {
        int ready = poll(&pfd, 1, (int)seconds * 1000);
        if (ready == -1 && errno == EINTR)
            continue;
        if (ready == -1)
            ERR("poll");
        if (ready == 0)
        {
            puts("Idle timeout");
            break;
        }
        if (pfd.revents & POLLNVAL)
            ERR("poll invalid descriptor");
        if (pfd.revents & (POLLIN | POLLHUP))
        {
            for (;;)
            {
                ssize_t n = read(STDIN_FILENO, chunk, sizeof(chunk));
                if (n == -1 && errno == EINTR)
                    continue;
                if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))
                    break;
                if (n == -1)
                    ERR("read");
                if (n == 0)
                {
                    if (used != 0)
                    {
                        line[used] = '\0';
                        finished = process_command(line, &balance);
                    }
                    finished = 1;
                    break;
                }
                for (ssize_t i = 0; i < n && !finished; i++)
                {
                    if (chunk[i] == '\n')
                    {
                        line[used] = '\0';
                        if (used != 0 && line[used - 1] == '\r')
                            line[used - 1] = '\0';
                        finished = process_command(line, &balance);
                        used = 0;
                    }
                    else
                    {
                        if (used == sizeof(line) - 1)
                        {
                            fprintf(stderr, "Command is too long\n");
                            return EXIT_FAILURE;
                        }
                        line[used++] = chunk[i];
                    }
                }
            }
        }
        if (pfd.revents & POLLERR)
            ERR("poll input error");
    }
    if (fcntl(STDIN_FILENO, F_SETFL, old_flags) == -1)
        ERR("fcntl restore");
    printf("Final balance: %lld\n", (long long)balance);
    return EXIT_SUCCESS;
}
