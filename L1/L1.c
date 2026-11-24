#define _XOPEN_SOURCE 700

#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <fcntl.h>

#define MAX_PATH 256

#define ERR(source)                                     \
    do                                                  \
    {                                                   \
        perror(source);                                 \
        fprintf(stderr, "%s:%d\n", __FILE__, __LINE__); \
        exit(EXIT_FAILURE);                             \
    } while (0)

static const char *colors[] = {"red", "yellow", "black", "white"};
static const char *codes[] = {"FF0000", "FFFF00", "000000", "FFFFFF"};

void usage(const char *name)
{
    fprintf(stderr, "USAGE: %s instructions\n", name);
    exit(EXIT_FAILURE);
}

void display_file(const char *name)
{
    struct stat st;

    if (lstat(name, &st) == -1)
    {
        printf("Cannot get information about %s: %s\n",
               name, strerror(errno));
        return;
    }

    char type;

    if (S_ISDIR(st.st_mode))
    {
        type = 'd';
    }
    else if (S_ISLNK(st.st_mode))
    {
        type = 'l';
    }
    else if (S_ISREG(st.st_mode))
    {
        if (access(name, X_OK) == 0)
            type = 'x';
        else
            type = 'f';
    }
    else
    {
        type = 'o';
    }

    printf("[%c] %ju: %s",
           type, (uintmax_t)st.st_ino, name);

    if (S_ISLNK(st.st_mode))
    {
        char target[MAX_PATH + 1];

        ssize_t n = readlink(name, target, MAX_PATH);

        if (n == -1)
        {
            printf(" -> (readlink error: %s)",
                   strerror(errno));
        }
        else
        {
            target[n] = '\0';
            printf(" -> %s", target);
        }
    }

    printf("\n");
}

void scan_dir(void)
{
    DIR *dir = opendir(".");

    if (dir == NULL)
    {
        printf("Cannot open directory: %s\n",
               strerror(errno));
        return;
    }

    struct dirent *entry;

    while (1)
    {
        errno = 0;
        entry = readdir(dir);

        if (entry == NULL)
        {
            if (errno != 0)
                printf("Cannot read directory: %s\n",
                       strerror(errno));
            break;
        }

        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0)
        {
            continue;
        }

        display_file(entry->d_name);
    }

    if (closedir(dir) == -1)
    {
        printf("Cannot close directory: %s\n",
               strerror(errno));
    }
}

void thieve(const char *name, const char *start_dir,
            int stolen[4])
{
    struct stat st;

    if (lstat(name, &st) == -1)
    {
        printf(" ~ Cannot inspect %s: %s\n",
               name, strerror(errno));
        return;
    }

    // Sprawdzenie czy przedmiot jest zwyklym plikiem
    if (!S_ISREG(st.st_mode))
    {
        printf(" ~ %s is not a regular file\n", name);
        return;
    }

    // Sprawdzenie uprawnien do odczytu
    if (access(name, R_OK) == 0)
    {
        printf(" ~ Read access is available\n");
    }
    else
    {
        printf(" ~ No read access; enabling it for everyone\n");

        mode_t new_mode = (st.st_mode & 07777) |
                          S_IRUSR | S_IRGRP | S_IROTH;

        if (chmod(name, new_mode) == -1)
        {
            printf(" ~ Cannot change read permissions: %s\n",
                   strerror(errno));
            return;
        }
    }

    // Otwarcie pliku
    int fd = open(name, O_RDONLY);

    if (fd == -1)
    {
        printf(" ~ Cannot open file: %s\n",
               strerror(errno));
        return;
    }

    // Odczyt pierwszych 6 znakow
    char code[6];
    size_t total = 0;

    while (total < sizeof(code))
    {
        ssize_t n = read(fd, code + total,
                         sizeof(code) - total);

        if (n == -1)
        {
            if (errno == EINTR)
                continue;

            printf(" ~ Cannot read file: %s\n",
                   strerror(errno));
            close(fd);
            return;
        }

        if (n == 0)
            break;

        total += (size_t)n;
    }

    if (close(fd) == -1)
    {
        printf(" ~ Cannot close file: %s\n",
               strerror(errno));
        return;
    }

    printf(" ~ First %zu characters: ", total);

    if (total > 0)
        fwrite(code, 1, total, stdout);

    printf("\n");

    // Rozpoznanie koloru
    int color = -1;

    if (total == sizeof(code))
    {
        for (int i = 0; i < 4; i++)
        {
            if (memcmp(code, codes[i], sizeof(code)) == 0)
            {
                color = i;
                break;
            }
        }
    }

    if (color == -1)
    {
        printf(" ~ No bead color detected\n");
        return;
    }

    printf(" ~ Color: %s\n", colors[color]);

    // Ponowne pobranie uprawnien
    if (lstat(name, &st) == -1)
    {
        printf(" ~ Cannot inspect permissions: %s\n",
               strerror(errno));
        return;
    }

    // Sprawdzenie uprawnien do zapisu
    if (access(name, W_OK) == 0)
    {
        printf(" ~ Write access is available\n");
    }
    else
    {
        printf(" ~ No write access; enabling it for everyone\n");

        mode_t new_mode = (st.st_mode & 07777) |
                          S_IWUSR | S_IWGRP | S_IWOTH;

        if (chmod(name, new_mode) == -1)
        {
            printf(" ~ Cannot change write permissions: %s\n",
                   strerror(errno));
            return;
        }
    }

    // Przygotowanie nazwy dowiazania
    char destination[MAX_PATH + 1];
    int linked = 0;

    for (int suffix = 0; suffix < 1000; suffix++)
    {
        int written;

        if (suffix == 0)
        {
            written = snprintf(destination,
                               sizeof(destination),
                               "%s/bead_%s",
                               start_dir, colors[color]);
        }
        else
        {
            written = snprintf(destination,
                               sizeof(destination),
                               "%s/bead_%s_%d",
                               start_dir, colors[color],
                               suffix);
        }

        if (written < 0 ||
            (size_t)written >= sizeof(destination))
        {
            printf(" ~ Destination path is too long\n");
            return;
        }

        // Utworzenie twardego dowiazania
        if (link(name, destination) == 0)
        {
            linked = 1;
            break;
        }

        if (errno != EEXIST)
        {
            printf(" ~ Cannot create hard link: %s\n",
                   strerror(errno));
            return;
        }
    }

    if (!linked)
    {
        printf(" ~ Cannot find a free bead filename\n");
        return;
    }

    // Usuniecie oryginalnego pliku
    if (unlink(name) == -1)
    {
        printf(" ~ Cannot remove original file: %s\n",
               strerror(errno));

        if (unlink(destination) == -1)
        {
            printf(" ~ Cannot remove new link either: %s\n",
                   strerror(errno));
        }

        return;
    }

    // Zapisanie zdobytego koralika
    stolen[color] = 1;

    printf(" ~ Stolen %s bead -> %s\n",
           colors[color], destination);
}

void analyze_file(const char *name, const char *start_dir,
                  int stolen[4])
{
    FILE *s1 = fopen(name, "r");

    if (s1 == NULL)
        ERR("fopen");

    char *line = NULL;
    size_t capacity = 0;
    ssize_t length;

    while ((length = getline(&line, &capacity, s1)) != -1)
    {
        // Usuniecie znaku nowej linii
        if (length > 0 && line[length - 1] == '\n')
        {
            line[--length] = '\0';
        }

        if (length > 0 && line[length - 1] == '\r')
        {
            line[--length] = '\0';
        }

        // Sprawdzenie dlugosci instrukcji
        if (length < 2 || length > 16)
        {
            fprintf(stderr,
                    "Invalid instruction length: %zd\n",
                    length);

            free(line);
            fclose(s1);
            exit(EXIT_FAILURE);
        }

        char command = line[0];
        const char *argument = line + 2;

        // Sprawdzenie poprawnosci polecenia
        if (command != 'g' &&
            command != 's' &&
            command != 'b' &&
            command != 't')
        {
            fprintf(stderr,
                    "Unknown instruction: %c\n",
                    command);

            free(line);
            fclose(s1);
            exit(EXIT_FAILURE);
        }

        if (command == 'g')
        {
            printf("> Moving to %s\n", argument);

            if (chdir(argument) == -1)
            {
                printf("Cannot change directory: %s\n",
                       strerror(errno));
            }
        }
        else if (command == 's')
        {
            printf("> Displaying file %s\n", argument);

            display_file(argument);
        }
        else if (command == 'b')
        {
            printf("> Listing directory contents\n");

            scan_dir();
        }
        else if (command == 't')
        {
            printf("> Stealing %s\n", argument);

            thieve(argument, start_dir, stolen);
        }
    }

    if (ferror(s1))
    {
        free(line);
        fclose(s1);
        ERR("getline");
    }

    free(line);

    if (fclose(s1) == EOF)
        ERR("fclose");
}

int main(int argc, char **argv)
{
    if (argc != 2)
        usage(argv[0]);

    // Zapamietanie katalogu startowego
    char start_dir[MAX_PATH + 1];

    if (getcwd(start_dir, sizeof(start_dir)) == NULL)
        ERR("getcwd");

    // Informacje o zdobytych koralikach
    int stolen[4] = {0, 0, 0, 0};

    // Wykonanie instrukcji
    analyze_file(argv[1], start_dir, stolen);

    // Wypisanie zdobytych koralikow
    printf("Stolen beads:");

    int count = 0;

    for (int i = 0; i < 4; i++)
    {
        if (stolen[i])
        {
            printf(" %s", colors[i]);
            count++;
        }
    }

    if (count == 0)
        printf(" none");

    printf("\n");

    return EXIT_SUCCESS;
}