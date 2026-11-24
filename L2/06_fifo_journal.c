#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))
#define LINE_SIZE 512

void write_all(int fd, const char *data, size_t size)
{
    while (size > 0)
    {
        ssize_t n = write(fd, data, size);
        if (n == -1 && errno == EINTR)
            continue;
        if (n <= 0)
            ERR("write");
        data += n;
        size -= (size_t)n;
    }
}

void ensure_fifo(const char *path)
{
    if (mkfifo(path, 0600) == -1 && errno != EEXIST)
        ERR("mkfifo");
    struct stat st;
    if (lstat(path, &st) == -1)
        ERR("lstat");
    if (!S_ISFIFO(st.st_mode))
    {
        fprintf(stderr, "Path is not a FIFO: %s\n", path);
        exit(EXIT_FAILURE);
    }
}

int save_event(int logfd, const char *text, unsigned long *counter)
{
    if (strcmp(text, "STOP") == 0)
        return 1;
    char output[LINE_SIZE + 64];
    int n = snprintf(output, sizeof(output), "[%06lu] %s\n", ++*counter, text);
    if (n < 0 || (size_t)n >= sizeof(output))
        ERR("snprintf");
    write_all(logfd, output, (size_t)n);
    printf("Recorded: %s\n", text);
    fflush(stdout);
    return 0;
}

void run_server(const char *path, const char *logpath)
{
    ensure_fifo(path);
    int logfd = open(logpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (logfd == -1)
        ERR("open log");
    unsigned long counter = 0;
    int finished = 0;
    printf("Listening on %s\n", path);
    fflush(stdout);
    while (!finished)
    {
        int fd = open(path, O_RDONLY);
        if (fd == -1 && errno == EINTR)
            continue;
        if (fd == -1)
            ERR("open FIFO");
        char chunk[128], line[LINE_SIZE];
        size_t used = 0;
        for (;;)
        {
            ssize_t n = read(fd, chunk, sizeof(chunk));
            if (n == -1 && errno == EINTR)
                continue;
            if (n == -1)
                ERR("read FIFO");
            if (n == 0)
                break;
            for (ssize_t i = 0; i < n && !finished; i++)
            {
                if (chunk[i] == '\n')
                {
                    line[used] = '\0';
                    finished = save_event(logfd, line, &counter);
                    used = 0;
                }
                else
                {
                    if (used == sizeof(line) - 1)
                    {
                        fprintf(stderr, "Event too long\n");
                        exit(EXIT_FAILURE);
                    }
                    line[used++] = chunk[i];
                }
            }
            if (finished)
                break;
        }
        if (used != 0 && !finished)
        {
            fprintf(stderr, "Discarded incomplete event\n");
        }
        if (close(fd) == -1)
            ERR("close FIFO");
    }
    if (close(logfd) == -1)
        ERR("close log");
    printf("Server stopped after %lu events\n", counter);
}

void send_event(const char *path, const char *text)
{
    size_t len = strlen(text);
    if (len == 0 || len >= LINE_SIZE - 1 || strchr(text, '\n') != NULL)
    {
        fprintf(stderr, "Event must contain 1..510 characters and no newline\n");
        exit(EXIT_FAILURE);
    }
    char message[LINE_SIZE];
    memcpy(message, text, len);
    message[len++] = '\n';
    int fd = open(path, O_WRONLY);
    if (fd == -1)
        ERR("open FIFO");
    ssize_t n;
    do
    {
        n = write(fd, message, len);
    } while (n == -1 && errno == EINTR);
    if (n != (ssize_t)len)
        ERR("write FIFO");
    if (close(fd) == -1)
        ERR("close FIFO");
}

int main(int argc, char **argv)
{
    if (argc == 4 && strcmp(argv[1], "serve") == 0)
        run_server(argv[2], argv[3]);
    else if (argc == 4 && strcmp(argv[1], "send") == 0)
        send_event(argv[2], argv[3]);
    else if (argc == 3 && strcmp(argv[1], "stop") == 0)
        send_event(argv[2], "STOP");
    else
    {
        fprintf(stderr, "Usage: %s serve fifo log\n       %s send fifo message\n       %s stop fifo\n", argv[0], argv[0], argv[0]);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
