#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))
#define PREFIX "APIKEY="
#define KEY_SIZE 16

int main(int argc, char **argv)
{
    if (argc != 2)
    {
        fprintf(stderr, "Usage: %s access.log\n", argv[0]);
        return EXIT_FAILURE;
    }
    int fd = open(argv[1], O_RDWR);
    if (fd == -1)
        ERR("open");
    struct stat st;
    if (fstat(fd, &st) == -1)
        ERR("fstat");
    if (!S_ISREG(st.st_mode) || st.st_size < 0)
    {
        fprintf(stderr, "Expected a regular file\n");
        return EXIT_FAILURE;
    }
    if (st.st_size == 0)
    {
        puts("Masked keys: 0");
        if (close(fd) == -1)
            ERR("close");
        return EXIT_SUCCESS;
    }
    size_t size = (size_t)st.st_size;
    char *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED)
        ERR("mmap");

    size_t masked = 0, prefix = strlen(PREFIX);
    for (size_t i = 0; i + prefix + KEY_SIZE <= size; i++)
    {
        if (memcmp(data + i, PREFIX, prefix) != 0)
            continue;
        size_t start = i + prefix;
        int valid = 1;
        for (size_t j = 0; j < KEY_SIZE; j++)
            if (!isxdigit((unsigned char)data[start + j]))
                valid = 0;
        if (start + KEY_SIZE < size && isalnum((unsigned char)data[start + KEY_SIZE]))
            valid = 0;
        if (!valid)
            continue;
        memset(data + start, 'X', KEY_SIZE - 4);
        masked++;
        i = start + KEY_SIZE - 1;
    }
    if (msync(data, size, MS_SYNC) == -1)
        ERR("msync");
    if (munmap(data, size) == -1)
        ERR("munmap");
    if (close(fd) == -1)
        ERR("close");
    printf("Masked keys: %zu\n", masked);
    return EXIT_SUCCESS;
}
