#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))

typedef struct
{
    uint32_t device_id;
    int32_t temperature;
    int32_t battery;
} Measurement;

void make_vectors(Measurement *m, struct iovec v[3])
{
    v[0] = (struct iovec){&m->device_id, sizeof(m->device_id)};
    v[1] = (struct iovec){&m->temperature, sizeof(m->temperature)};
    v[2] = (struct iovec){&m->battery, sizeof(m->battery)};
}

int transfer_record(int fd, Measurement *m, int writing)
{
    struct iovec v[3];
    make_vectors(m, v);
    int index = 0;
    size_t transferred = 0;
    while (index < 3)
    {
        ssize_t n = writing ? writev(fd, &v[index], 3 - index) : readv(fd, &v[index], 3 - index);
        if (n == -1 && errno == EINTR)
            continue;
        if (n == -1)
            ERR(writing ? "writev" : "readv");
        if (n == 0)
        {
            if (!writing && transferred == 0)
                return 0;
            fprintf(stderr, "Incomplete measurement record\n");
            exit(EXIT_FAILURE);
        }
        transferred += (size_t)n;
        size_t advance = (size_t)n;
        while (advance > 0)
        {
            if (advance >= v[index].iov_len)
            {
                advance -= v[index].iov_len;
                index++;
            }
            else
            {
                v[index].iov_base = (char *)v[index].iov_base + advance;
                v[index].iov_len -= advance;
                advance = 0;
            }
        }
    }
    return 1;
}

void create_sample(const char *path)
{
    Measurement samples[] = {{101, 223, 88}, {102, -35, 14}, {103, 271, 63}};
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd == -1)
        ERR("open");
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); i++)
        transfer_record(fd, &samples[i], 1);
    if (close(fd) == -1)
        ERR("close");
}

int32_t parse_offset(const char *text)
{
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno || end == text || *end != '\0' || value < -10000 || value > 10000)
    {
        fprintf(stderr, "Calibration offset must be between -10000 and 10000\n");
        exit(EXIT_FAILURE);
    }
    return (int32_t)value;
}

void process(const char *input, const char *output, int calibrate, int32_t offset)
{
    int in = open(input, O_RDONLY);
    if (in == -1)
        ERR("open input");
    int out = -1;
    if (calibrate)
    {
        out = open(output, O_WRONLY | O_CREAT, 0644);
        if (out == -1)
            ERR("open output");
        struct stat a, b;
        if (fstat(in, &a) == -1 || fstat(out, &b) == -1)
            ERR("fstat");
        if (a.st_dev == b.st_dev && a.st_ino == b.st_ino)
        {
            fprintf(stderr, "Input and output must be different files\n");
            exit(EXIT_FAILURE);
        }
        if (ftruncate(out, 0) == -1)
            ERR("ftruncate");
    }
    Measurement m;
    while (transfer_record(in, &m, 0))
    {
        int64_t next = (int64_t)m.temperature + offset;
        if (next < INT32_MIN || next > INT32_MAX)
        {
            fprintf(stderr, "Temperature overflow\n");
            exit(EXIT_FAILURE);
        }
        m.temperature = (int32_t)next;
        printf("Device %u: temperature=%d battery=%d%%\n", m.device_id, m.temperature, m.battery);
        if (calibrate)
            transfer_record(out, &m, 1);
    }
    if (close(in) == -1)
        ERR("close input");
    if (out != -1 && close(out) == -1)
        ERR("close output");
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "sample") == 0)
        create_sample(argv[2]);
    else if (argc == 3 && strcmp(argv[1], "show") == 0)
        process(argv[2], NULL, 0, 0);
    else if (argc == 5 && strcmp(argv[1], "calibrate") == 0)
        process(argv[2], argv[3], 1, parse_offset(argv[4]));
    else
    {
        fprintf(stderr, "Usage: %s sample|show file\n       %s calibrate input output offset\n", argv[0], argv[0]);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
