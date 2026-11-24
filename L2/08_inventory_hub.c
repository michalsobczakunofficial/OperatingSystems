#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))
#define ITEMS 100
#define MAX_SOURCES 4
#define LINE_SIZE 128

typedef struct
{
    struct pollfd pfd;
    int keeper;
    const char *name;
    char line[LINE_SIZE];
    size_t used;
} Source;

void write_all(int fd, const void *data, size_t size)
{
    const char *p = data;
    while (size > 0)
    {
        ssize_t n = write(fd, p, size);
        if (n == -1 && errno == EINTR)
            continue;
        if (n <= 0)
            ERR("write");
        p += n;
        size -= (size_t)n;
    }
}

void read_all(int fd, void *data, size_t size)
{
    char *p = data;
    while (size > 0)
    {
        ssize_t n = read(fd, p, size);
        if (n == -1 && errno == EINTR)
            continue;
        if (n == -1)
            ERR("read");
        if (n == 0)
        {
            fprintf(stderr, "Unexpected end of inventory file\n");
            exit(EXIT_FAILURE);
        }
        p += n;
        size -= (size_t)n;
    }
}

void open_source(Source *s, const char *name)
{
    if (mkfifo(name, 0600) == -1 && errno != EEXIST)
        ERR("mkfifo");
    struct stat st;
    if (lstat(name, &st) == -1)
        ERR("lstat");
    if (!S_ISFIFO(st.st_mode))
    {
        fprintf(stderr, "Not a FIFO: %s\n", name);
        exit(EXIT_FAILURE);
    }
    int fd = open(name, O_RDONLY | O_NONBLOCK);
    if (fd == -1)
        ERR("open reader");
    int keeper = open(name, O_WRONLY | O_NONBLOCK);
    if (keeper == -1)
        ERR("open keeper");
    s->pfd = (struct pollfd){fd, POLLIN, 0};
    s->keeper = keeper;
    s->name = name;
    s->used = 0;
}

void close_source(Source *s)
{
    if (close(s->pfd.fd) == -1 || close(s->keeper) == -1)
        ERR("close source");
    s->pfd.fd = -1;
}

void update_stock(int fd, int id, int delta)
{
    off_t offset = (off_t)id * (off_t)sizeof(int32_t);
    if (lseek(fd, offset, SEEK_SET) == -1)
        ERR("lseek read");
    int32_t current;
    read_all(fd, &current, sizeof(current));
    int64_t next = (int64_t)current + delta;
    if (next < 0 || next > INT32_MAX)
    {
        fprintf(stderr, "Rejected update for item %d: stock would be out of range\n", id);
        return;
    }
    int32_t updated = (int32_t)next;
    if (lseek(fd, offset, SEEK_SET) == -1)
        ERR("lseek write");
    write_all(fd, &updated, sizeof(updated));
    printf("Item %02d: %d -> %d\n", id, current, updated);
    fflush(stdout);
}

int process_line(Source *s, int fd)
{
    s->line[s->used] = '\0';
    if (strcmp(s->line, "STOP") == 0)
        return 1;
    int id, delta;
    char extra;
    if (sscanf(s->line, "%d %d %c", &id, &delta, &extra) != 2 || id < 0 || id >= ITEMS || delta < -1000 || delta > 1000)
    {
        fprintf(stderr, "Rejected message from %s: %s\n", s->name, s->line);
        return 0;
    }
    update_stock(fd, id, delta);
    return 0;
}

int receive_updates(Source *s, int fd)
{
    char buf[256];
    for (;;)
    {
        ssize_t n = read(s->pfd.fd, buf, sizeof(buf));
        if (n == -1 && errno == EINTR)
            continue;
        if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return 0;
        if (n == -1)
            ERR("read FIFO");
        if (n == 0)
            return 1;
        for (ssize_t i = 0; i < n; i++)
        {
            if (buf[i] == '\n')
            {
                int finished = process_line(s, fd);
                s->used = 0;
                if (finished)
                    return 1;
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

void show_report(int fd)
{
    size_t size = ITEMS * sizeof(int32_t);
    int32_t *stock = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
    if (stock == MAP_FAILED)
        ERR("mmap");
    int64_t total = 0;
    puts("Final inventory:");
    for (int i = 0; i < ITEMS; i++)
    {
        if (stock[i] != 0)
            printf("Item %02d: %d\n", i, stock[i]);
        total += stock[i];
    }
    printf("Total units: %lld\n", (long long)total);
    if (munmap(stock, size) == -1)
        ERR("munmap");
}

int main(int argc, char **argv)
{
    if (argc < 4 || argc > MAX_SOURCES + 2)
    {
        fprintf(stderr, "Usage: %s inventory.bin fifo1 fifo2 [fifo3 fifo4]\n", argv[0]);
        return EXIT_FAILURE;
    }
    int n = argc - 2;
    for (int i = 2; i < argc; i++)
        for (int j = i + 1; j < argc; j++)
            if (strcmp(argv[i], argv[j]) == 0)
            {
                fprintf(stderr, "FIFO paths must be different\n");
                return EXIT_FAILURE;
            }
    int fd = open(argv[1], O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd == -1)
        ERR("open inventory");
    if (ftruncate(fd, ITEMS * (off_t)sizeof(int32_t)) == -1)
        ERR("ftruncate");

    Source sources[MAX_SOURCES];
    for (int i = 0; i < n; i++)
        open_source(&sources[i], argv[i + 2]);
    printf("Inventory hub ready on %d channels\n", n);
    fflush(stdout);
    int active = n;
    while (active > 0)
    {
        struct pollfd fds[MAX_SOURCES];
        for (int i = 0; i < n; i++)
            fds[i] = sources[i].pfd;
        int ready = poll(fds, (nfds_t)n, -1);
        if (ready == -1 && errno == EINTR)
            continue;
        if (ready == -1)
            ERR("poll");
        for (int i = 0; i < n; i++)
        {
            if (sources[i].pfd.fd == -1)
                continue;
            if (fds[i].revents & POLLNVAL)
                ERR("poll invalid descriptor");
            int finished = 0;
            if (fds[i].revents & (POLLIN | POLLHUP))
                finished = receive_updates(&sources[i], fd);
            if (fds[i].revents & POLLERR)
                ERR("poll source error");
            if (finished)
            {
                close_source(&sources[i]);
                active--;
            }
        }
    }
    if (fsync(fd) == -1)
        ERR("fsync");
    show_report(fd);
    if (close(fd) == -1)
        ERR("close inventory");
    return EXIT_SUCCESS;
}
