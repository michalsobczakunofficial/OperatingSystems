#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))
#define NAME_SIZE 24

typedef struct
{
    char name[NAME_SIZE];
    int32_t score;
} Player;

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

int read_exact(int fd, void *data, size_t size)
{
    char *p = data;
    size_t done = 0;
    while (done < size)
    {
        ssize_t n = read(fd, p + done, size - done);
        if (n == -1 && errno == EINTR)
            continue;
        if (n == -1)
            ERR("read");
        if (n == 0)
        {
            if (done == 0)
                return 0;
            fprintf(stderr, "Incomplete player record\n");
            exit(EXIT_FAILURE);
        }
        done += (size_t)n;
    }
    return 1;
}

long parse_long(const char *text)
{
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno || *end != '\0' || end == text)
    {
        fprintf(stderr, "Invalid number: %s\n", text);
        exit(EXIT_FAILURE);
    }
    return value;
}

void create_board(const char *path)
{
    Player players[] = {{"Falcons", 0}, {"Wolves", 0}, {"Sharks", 0}, {"Tigers", 0}};
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd == -1)
        ERR("open");
    write_all(fd, players, sizeof(players));
    if (close(fd) == -1)
        ERR("close");
}

void show_board(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd == -1)
        ERR("open");
    Player player;
    int index = 0;
    while (read_exact(fd, &player, sizeof(player)))
    {
        player.name[NAME_SIZE - 1] = '\0';
        printf("%d: %-24s %d\n", index++, player.name, player.score);
    }
    if (close(fd) == -1)
        ERR("close");
}

void add_points(const char *path, long index, long points)
{
    if (index < 0 || index > 100000 || points < 0 || points > INT32_MAX)
    {
        fprintf(stderr, "Invalid player index or points\n");
        exit(EXIT_FAILURE);
    }
    int fd = open(path, O_RDWR);
    if (fd == -1)
        ERR("open");
    off_t size = lseek(fd, 0, SEEK_END);
    if (size == -1)
        ERR("lseek");
    if (size % (off_t)sizeof(Player) != 0 || index >= size / (off_t)sizeof(Player))
    {
        fprintf(stderr, "Unknown player index or corrupted file\n");
        exit(EXIT_FAILURE);
    }
    off_t offset = (off_t)index * (off_t)sizeof(Player);
    if (lseek(fd, offset, SEEK_SET) == -1)
        ERR("lseek");
    Player player;
    if (!read_exact(fd, &player, sizeof(player)))
        ERR("read");
    if (player.score > INT32_MAX - points)
    {
        fprintf(stderr, "Score overflow\n");
        exit(EXIT_FAILURE);
    }
    player.score += (int32_t)points;
    if (lseek(fd, offset, SEEK_SET) == -1)
        ERR("lseek");
    write_all(fd, &player, sizeof(player));
    if (close(fd) == -1)
        ERR("close");
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "init") == 0)
        create_board(argv[2]);
    else if (argc == 3 && strcmp(argv[1], "show") == 0)
        show_board(argv[2]);
    else if (argc == 5 && strcmp(argv[1], "add") == 0)
        add_points(argv[2], parse_long(argv[3]), parse_long(argv[4]));
    else
    {
        fprintf(stderr, "Usage: %s init|show file\n       %s add file index points\n", argv[0], argv[0]);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
