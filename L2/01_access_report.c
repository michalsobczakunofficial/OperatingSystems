#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))
#define BUFFER_SIZE 512
#define LINE_SIZE 2048

void write_all(int fd, const char *buf, size_t len)
{
    while (len > 0)
    {
        ssize_t n = write(fd, buf, len);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            ERR("write");
        buf += n;
        len -= (size_t)n;
    }
}

void process_line(int fd, const char *line, size_t len, size_t *matches)
{
    if (len >= 5 && memcmp(line, "FAIL ", 5) == 0)
    {
        write_all(fd, line, len);
        write_all(fd, "\n", 1);
        (*matches)++;
    }
}

int main(int argc, char **argv)
{
    if (argc != 3)
    {
        fprintf(stderr, "Usage: %s input.log failed.log\n", argv[0]);
        return EXIT_FAILURE;
    }

    int input = open(argv[1], O_RDONLY);
    if (input == -1)
        ERR("open input");
    int output = open(argv[2], O_WRONLY | O_CREAT, 0644);
    if (output == -1)
        ERR("open output");

    struct stat a, b;
    if (fstat(input, &a) == -1 || fstat(output, &b) == -1)
        ERR("fstat");
    if (a.st_dev == b.st_dev && a.st_ino == b.st_ino)
    {
        fprintf(stderr, "Input and output must be different files\n");
        return EXIT_FAILURE;
    }
    if (ftruncate(output, 0) == -1)
        ERR("ftruncate");

    char chunk[BUFFER_SIZE], line[LINE_SIZE];
    size_t used = 0, matches = 0;
    for (;;)
    {
        ssize_t n = read(input, chunk, sizeof(chunk));
        if (n == -1 && errno == EINTR)
            continue;
        if (n == -1)
            ERR("read");
        if (n == 0)
            break;
        for (ssize_t i = 0; i < n; i++)
        {
            if (chunk[i] == '\n')
            {
                process_line(output, line, used, &matches);
                used = 0;
            }
            else
            {
                if (used == sizeof(line))
                {
                    fprintf(stderr, "Input line is too long\n");
                    return EXIT_FAILURE;
                }
                line[used++] = chunk[i];
            }
        }
    }
    if (used != 0)
        process_line(output, line, used, &matches);
    if (close(input) == -1 || close(output) == -1)
        ERR("close");
    printf("Failed requests: %zu\n", matches);
    return EXIT_SUCCESS;
}
