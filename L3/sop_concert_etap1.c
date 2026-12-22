#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "discography.h"

// To sa zalozone nazwy pol w discography.h (wersja treningowa).
typedef struct {
    const char *title;
    const char *album;
} Song;

typedef struct {
    Song *songs;
    int total_songs;
    unsigned int seed;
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
        // Powtorz sen, jesli przerwal go sygnal.
    }
}

static void *worker(void *ptr) {
    Args *args = ptr;
    int index = (int)(rand_r(&args->seed) % (unsigned)args->total_songs);
    const Song *song = &args->songs[index];

    int milliseconds = MIN_DURATION +
        (int)(rand_r(&args->seed) %
              (unsigned)(MAX_DURATION - MIN_DURATION + 1));

    printf("Singing '%s' from '%s'\n", song->title, song->album);
    sleep_ms(milliseconds);
    printf("Finished '%s' from '%s'\n", song->title, song->album);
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
    // Etap 1 wykorzystuje tylko a.
    (void)s;
    (void)n;

    discography_t *discography = load_discography(a);
    if (discography == NULL) {
        fprintf(stderr, "Blad wczytywania dyskografii\n");
        return 1;
    }

    // Robimy plaska liste piosenek: jedna pozycja = jeden utwor.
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

    Song *songs = malloc((size_t)total * sizeof(*songs));
    if (songs == NULL) {
        perror("malloc");
        return 1;
    }

    int k = 0;
    for (int album = 0; album < a; album++) {
        for (int j = 0; j < discography->albums[album].song_count; j++) {
            songs[k].title = discography->albums[album].songs[j].title;
            songs[k].album = discography->albums[album].name;
            k++;
        }
    }

    Args args = {
        .songs = songs,
        .total_songs = total,
        .seed = (unsigned int)time(NULL)
    };

    pthread_t thread;
    int err = pthread_create(&thread, NULL, worker, &args);
    if (err != 0) {
        fprintf(stderr, "pthread_create: %d\n", err);
        free(songs);
        return 1;
    }

    err = pthread_join(thread, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_join: %d\n", err);
        // W prawidlowo utworzonym, nieodlaczonym watku nie oczekujemy bledu.
        return 1;
    }

    free(songs);
    // Biblioteka prowadzacego moze udostepniac funkcje zwalniania
    // dyskografii; gdy ja poznasz, wywolaj ja tutaj.
    return 0;
}
