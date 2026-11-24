#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))
#define MAX_SOURCES 4
#define LINE_SIZE 256

typedef struct
{
    struct pollfd pollfd;
    int keeper;
    char line[LINE_SIZE];
    size_t used;
    const char *name;
} Source;

void start_source(Source *s, const char *path)
{
    if (mkfifo(path, 0600) == -1 && errno != EEXIST)
        ERR("mkfifo");
    struct stat st;
    if (lstat(path, &st) == -1)
        ERR("lstat");
    if (!S_ISFIFO(st.st_mode))
    {
        fprintf(stderr, "Not a FIFO: %s\n", path);
        exit(EXIT_FAILURE);
    }
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd == -1)
        ERR("open reader");
    int keeper = open(path, O_WRONLY | O_NONBLOCK);
    if (keeper == -1)
        ERR("open keeper");
    s->pollfd = (struct pollfd){fd, POLLIN, 0};
    s->keeper = keeper;
    s->used = 0;
    s->name = path;
}

void stop_source(Source *s)
{
    if (close(s->pollfd.fd) == -1 || close(s->keeper) == -1)
        ERR("close");
    s->pollfd.fd = -1;
    s->keeper = -1;
}

int receive(Source *s)
{
    char buf[128];
    for (;;)
    {
        ssize_t n = read(s->pollfd.fd, buf, sizeof(buf));
        if (n == -1 && errno == EINTR)
            continue;
        if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return 0;
        if (n == -1)
            ERR("read");
        if (n == 0)
            return 1;
        for (ssize_t i = 0; i < n; i++)
        {
            if (buf[i] == '\n')
            {
                s->line[s->used] = '\0';
                if (strcmp(s->line, "STOP") == 0)
                    return 1;
                printf("[%s] %s\n", s->name, s->line);
                fflush(stdout);
                s->used = 0;
            }
            else
            {
                if (s->used == sizeof(s->line) - 1)
                {
                    fprintf(stderr, "Message too long on %s\n", s->name);
                    exit(EXIT_FAILURE);
                }
                s->line[s->used++] = buf[i];
            }
        }
    }
}

int main(int argc, char **argv)
{
    if (argc < 3 || argc > MAX_SOURCES + 1)
    {
        fprintf(stderr, "Usage: %s fifo1 fifo2 [fifo3 fifo4]\n", argv[0]);
        return EXIT_FAILURE;
    }
    for (int i = 1; i < argc; i++)
        for (int j = i + 1; j < argc; j++)
            if (strcmp(argv[i], argv[j]) == 0)
            {
                fprintf(stderr, "FIFO paths must be different\n");
                return EXIT_FAILURE;
            }
    Source sources[MAX_SOURCES];
    int n = argc - 1;
    for (int i = 0; i < n; i++)
        start_source(&sources[i], argv[i + 1]);
    printf("Watching %d FIFO channels\n", n);
    fflush(stdout);
    int active = n;
    while (active > 0)
    {
        struct pollfd fds[MAX_SOURCES];
        for (int i = 0; i < n; i++)
            fds[i] = sources[i].pollfd;
        int ready = poll(fds, (nfds_t)n, 3000);
        if (ready == -1 && errno == EINTR)
            continue;
        if (ready == -1)
            ERR("poll");
        if (ready == 0)
        {
            puts("No messages for 3 seconds");
            fflush(stdout);
            continue;
        }
        for (int i = 0; i < n; i++)
        {
            if (sources[i].pollfd.fd == -1)
                continue;
            if (fds[i].revents & POLLNVAL)
                ERR("poll invalid descriptor");
            int finished = 0;
            if (fds[i].revents & (POLLIN | POLLHUP))
                finished = receive(&sources[i]);
            if (fds[i].revents & POLLERR)
                ERR("poll input error");
            if (finished)
            {
                stop_source(&sources[i]);
                active--;
            }
        }
    }
    puts("All sources stopped");
    return EXIT_SUCCESS;
}
