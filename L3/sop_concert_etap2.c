#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "discography.h"

// Jedna pozycja w katalogu = jedna konkretna piosenka.
typedef struct {
    const char *title;
    const char *album;
    pthread_mutex_t mutex; // Blokada TYLKO tej piosenki
} Song;

typedef struct {
    Song *songs;
    int total_songs;
    int scene;             // 1, 2, ..., s
    int n;                 // Ile piosenek zaspiewa scena
    unsigned int seed;     // Oddzielny generator dla kazdego watku
} Args;

static int parse_positive(const char *text, int *result) {
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno != 0 || text == end || *end != '\0' ||
        value < 1 || value > INT_MAX)
        return 0;
    *result = (int)value;
    return 1;
}

static void sleep_ms(int milliseconds) {
    struct timespec ts = {
        .tv_sec = milliseconds / 1000,
        .tv_nsec = (milliseconds % 1000) * 1000000L
    };
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
        // Doczekaj do konca piosenki.
    }
}

static void *worker(void *ptr) {
    Args *args = ptr;

    for (int t = 0; t < args->n; t++) {
        int index = (int)(rand_r(&args->seed) % (unsigned)args->total_songs);
        Song *song = &args->songs[index];

        int milliseconds = MIN_DURATION +
            (int)(rand_r(&args->seed) %
                  (unsigned)(MAX_DURATION - MIN_DURATION + 1));

        // Gdy inna scena gra TEN SAM utwor, czekamy tutaj.
        pthread_mutex_lock(&song->mutex);

        printf("[%d] Singing '%s' from '%s'\n",
               args->scene, song->title, song->album);
        sleep_ms(milliseconds);
        printf("[%d] Finished '%s' from '%s'\n",
               args->scene, song->title, song->album);

        pthread_mutex_unlock(&song->mutex);
    }
    return NULL;
}

int main(int argc, char **argv) {
    int a, s, n;
    if (argc != 4 ||
        !parse_positive(argc > 1 ? argv[1] : "", &a) ||
        !parse_positive(argc > 2 ? argv[2] : "", &s) ||
        !parse_positive(argc > 3 ? argv[3] : "", &n) ||
        a > MAX_ALBUMS) {
        fprintf(stderr, "Uzycie: %s <a:1..MAX_ALBUMS> <s:>0> <n:>0>\n", argv[0]);
        return 1;
    }

    discography_t *discography = load_discography(a);
    if (discography == NULL) {
        fprintf(stderr, "Blad wczytywania dyskografii\n");
        return 1;
    }

    int total = 0;
    for (int album = 0; album < a; album++) {
        int count = discography->albums[album].song_count;
        if (count < 0 || count > INT_MAX - total) {
            fprintf(stderr, "Bledna liczba utworow\n");
            return 1;
        }
        total += count;
    }
    if (total == 0) {
        fprintf(stderr, "Brak piosenek w dyskografii\n");
        return 1;
    }

    Song *songs = calloc((size_t)total, sizeof(*songs));
    if (songs == NULL) {
        perror("calloc songs");
        return 1;
    }

    // Zapisujemy utwory w jednej tablicy: indeks jednoznacznie
    // wskazuje piosenke, nawet gdy dwa albumy maja utwor nr 0.
    int k = 0;
    for (int album = 0; album < a; album++) {
        for (int j = 0; j < discography->albums[album].song_count; j++) {
            songs[k].title = discography->albums[album].songs[j].title;
            songs[k].album = discography->albums[album].name;
            k++;
        }
    }

    int initialized = 0;
    for (int i = 0; i < total; i++) {
        int err = pthread_mutex_init(&songs[i].mutex, NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_mutex_init: %d\n", err);
            break;
        }
        initialized++;
    }
    if (initialized != total) {
        for (int i = 0; i < initialized; i++)
            pthread_mutex_destroy(&songs[i].mutex);
        free(songs);
        return 1;
    }

    pthread_t *threads = malloc((size_t)s * sizeof(*threads));
    Args *args = malloc((size_t)s * sizeof(*args));
    if (threads == NULL || args == NULL) {
        perror("malloc threads/args");
        free(threads);
        free(args);
        for (int i = 0; i < total; i++)
            pthread_mutex_destroy(&songs[i].mutex);
        free(songs);
        return 1;
    }

    int created = 0;
    for (int i = 0; i < s; i++) {
        args[i].songs = songs;
        args[i].total_songs = total;
        args[i].scene = i + 1;
        args[i].n = n;
        args[i].seed = (unsigned int)time(NULL)
            ^ ((unsigned int)(i + 1) * 2654435761u);

        int err = pthread_create(&threads[i], NULL, worker, &args[i]);
        if (err != 0) {
            fprintf(stderr, "pthread_create: %d\n", err);
            break;
        }
        created++;
    }

    for (int i = 0; i < created; i++) {
        int err = pthread_join(threads[i], NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_join: %d\n", err);
            // Nie powinno sie zdarzyc dla poprawnego pthread_create.
            // Przy takiej awarii nie zwalniaj danych aktywnego watku.
            return 1;
        }
    }

    free(threads);
    free(args);
    for (int i = 0; i < total; i++)
        pthread_mutex_destroy(&songs[i].mutex);
    free(songs);
    // Zwolnienie discography zalezy od rzeczywistego API.
    return created == s ? 0 : 1;
}
