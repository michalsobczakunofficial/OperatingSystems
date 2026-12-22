#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "discography.h"

/*
 * KONCERT TAYLOR SWIFT - ETAPY 1 + 2 + 3 + 4 (24 pkt)
 *
 * UWAGA: Nazwy pol w discography_t sa z PRZYKLADOWEGO discography.h.
 * Do prawdziwego naglowka od prowadzacego dopasuj build_songs().
 *
 * 1. Losowanie i spiewanie piosenki w watku.
 * 2. s scen, po n piosenek, osobny mutex dla kazdego utworu.
 * 3. Osobny watek sigwait(SIGINT); konczymy biezace piosenki,
 *    nie zaczynamy nowych; nawet po wykonaniu wszystkich n utworow
 *    program nie wychodzi przed otrzymaniem SIGINT.
 * 4. Polowa utworow probuje zaprosic Taylor. trylock: gdy zajeta,
 *    gra bez niej. Wystep z Taylor blokuje ja na czas calej piosenki.
 */

typedef struct {
    const char *title;
    const char *album;
    pthread_mutex_t mutex;  // Etap 2: jeden mutex dla JEDNEJ piosenki
} Song;

typedef struct {
    Song *songs;
    int total_songs;
    int stop;                // Etap 3: flaga STOP, chroniona state_mutex
    pthread_mutex_t state_mutex;
    pthread_mutex_t taylor_mutex; // Etap 4: jedna Taylor dla wszystkich scen
} Shared;

typedef struct {
    Shared *shared;
    int scene;              // Sceny: 1, 2, ..., s
    int n;                  // Liczba piosenek na scene
    unsigned int seed;      // Stan rand_r osobny dla kazdego watku
} Args;

static int parse_positive(const char *text, int *out) {
    char *end = NULL;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno != 0 || text == end || *end != '\0' ||
        value < 1 || value > INT_MAX)
        return 0;
    *out = (int)value;
    return 1;
}

static void sleep_ms(int milliseconds) {
    struct timespec ts = {
        .tv_sec = milliseconds / 1000,
        .tv_nsec = (long)(milliseconds % 1000) * 1000000L
    };
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
        // Biezaca piosenka ma zostac DOKONCZONA.
    }
}

/* Etap 2: plaska tablica — kazdy utwor ma UNIKALNY indeks i mutex. */
static Song *build_songs(discography_t *d, int album_count, int *total_out) {
    int total = 0;
    for (int a = 0; a < album_count; a++) {
        int count = d->albums[a].song_count;
        if (count < 0 || count > INT_MAX - total)
            return NULL;
        total += count;
    }
    if (total == 0)
        return NULL;

    Song *songs = calloc((size_t)total, sizeof(*songs));
    if (!songs)
        return NULL;

    int k = 0;
    for (int a = 0; a < album_count; a++) {
        for (int j = 0; j < d->albums[a].song_count; j++) {
            songs[k].title = d->albums[a].songs[j].title;
            songs[k].album = d->albums[a].name;
            k++;
        }
    }
    *total_out = total;
    return songs;
}

/* Etap 3: osobny watek odbiera SIGINT bez asynchronicznego handlera. */
static void *signal_worker(void *ptr) {
    Shared *s = ptr;
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);

    int signum = 0;
    int err = sigwait(&signals, &signum);
    if (err != 0) {
        fprintf(stderr, "sigwait: %s\n", strerror(err));
    }

    pthread_mutex_lock(&s->state_mutex);
    s->stop = 1;
    if (err == 0)
        puts("\nOtrzymano SIGINT: konczymy biezace piosenki.");
    pthread_mutex_unlock(&s->state_mutex);
    return NULL;
}

/* Etapy 1, 2, 3: scena spiewa do n piosenek albo do STOP. */
static void *worker(void *ptr) {
    Args *a = ptr;
    Shared *s = a->shared;

    for (int t = 0; t < a->n; t++) {
        // Wczesne sprawdzenie STOP — bez zbednego czekania na mutex.
        pthread_mutex_lock(&s->state_mutex);
        int stop = s->stop;
        pthread_mutex_unlock(&s->state_mutex);
        if (stop)
            break;

        int index = (int)(rand_r(&a->seed) % (unsigned)s->total_songs);
        Song *song = &s->songs[index];
        int invite_taylor = (int)(rand_r(&a->seed) % 2U);
        int duration = MIN_DURATION + (int)(rand_r(&a->seed) %
            (unsigned)(MAX_DURATION - MIN_DURATION + 1));

        // Etap 2: jezeli ktos gra TEN utwor, poczekaj.
        pthread_mutex_lock(&song->mutex);

        // Etap 3: ponownie sprawdz STOP! Sygnal mogl nadejsc,
        // gdy czekalismy na song->mutex. Nie wolno zaczac nowej.
        pthread_mutex_lock(&s->state_mutex);
        if (s->stop) {
            pthread_mutex_unlock(&s->state_mutex);
            pthread_mutex_unlock(&song->mutex);
            break;
        }

        // Etap 4: nie blokuj sie na Taylor, bo wtedy inna scena
        // moglaby czekac zbyt dlugo. Jezeli zajeta, gramy bez niej.
        int with_taylor = 0;
        if (invite_taylor) {
            int rc = pthread_mutex_trylock(&s->taylor_mutex);
            if (rc == 0) {
                with_taylor = 1;  // Trzymamy taylor_mutex az do Finished.
            } else if (rc == EBUSY) {
                printf("[%d] Taylor is busy :(\n", a->scene);
            } else {
                fprintf(stderr, "pthread_mutex_trylock: %s\n", strerror(rc));
            }
        }

        // Zaczecie utworu jest zsynchronizowane z ustawianiem STOP.
        printf("[%d] Singing '%s' from '%s'%s\n",
               a->scene, song->title, song->album,
               with_taylor ? " with Taylor!" : "");
        pthread_mutex_unlock(&s->state_mutex);

        sleep_ms(duration);
        printf("[%d] Finished '%s' from '%s'%s\n",
               a->scene, song->title, song->album,
               with_taylor ? " with Taylor!" : "");

        if (with_taylor)
            pthread_mutex_unlock(&s->taylor_mutex);
        pthread_mutex_unlock(&song->mutex);
    }

    printf("[%d] See you next time!\n", a->scene);
    return NULL;
}

int main(int argc, char **argv) {
    int albums, scenes, n;
    if (argc != 4 ||
        !parse_positive(argc > 1 ? argv[1] : "", &albums) ||
        !parse_positive(argc > 2 ? argv[2] : "", &scenes) ||
        !parse_positive(argc > 3 ? argv[3] : "", &n) ||
        albums > MAX_ALBUMS) {
        fprintf(stderr, "Uzycie: %s <a:1..MAX_ALBUMS> <s:>0> <n:>0>\n", argv[0]);
        return 1;
    }

    int result = 1;  // Domyslnie blad; sukces ustawiamy po zakonczeniu.

    discography_t *discography = load_discography(albums);
    if (!discography) {
        fprintf(stderr, "Blad wczytywania dyskografii\n");
        return 1;
    }

    int total = 0;
    Song *songs = build_songs(discography, albums, &total);
    if (!songs) {
        fprintf(stderr, "Brak piosenek lub blad alokacji\n");
        return 1;
    }

    int initialized = 0;
    for (int i = 0; i < total; i++) {
        int err = pthread_mutex_init(&songs[i].mutex, NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_mutex_init: %s\n", strerror(err));
            for (int j = 0; j < initialized; j++)
                pthread_mutex_destroy(&songs[j].mutex);
            free(songs);
            return 1;
        }
        initialized++;
    }

    Shared shared = {
        .songs = songs,
        .total_songs = total,
        .stop = 0
    };
    int err = pthread_mutex_init(&shared.state_mutex, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_mutex_init: %s\n", strerror(err));
        goto cleanup_songs;
    }
    err = pthread_mutex_init(&shared.taylor_mutex, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_mutex_init (Taylor): %s\n", strerror(err));
        goto cleanup_state;
    }

    pthread_t *threads = malloc((size_t)scenes * sizeof(*threads));
    Args *args = malloc((size_t)scenes * sizeof(*args));
    if (!threads || !args) {
        perror("malloc");
        free(threads);
        free(args);
        goto cleanup_taylor;
    }

    // Koniecznie PRZED pthread_create: nowe watki dziedzicza maske.
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    err = pthread_sigmask(SIG_BLOCK, &signals, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_sigmask: %s\n", strerror(err));
        goto cleanup_arrays;
    }

    pthread_t signal_thread;
    err = pthread_create(&signal_thread, NULL, signal_worker, &shared);
    if (err != 0) {
        fprintf(stderr, "pthread_create (sygnaly): %s\n", strerror(err));
        goto cleanup_arrays;
    }

    printf("PID: %ld. Koncert trwa. Ctrl+C konczy koncert.\n", (long)getpid());
    fflush(stdout);

    int created = 0;
    for (int i = 0; i < scenes; i++) {
        args[i].shared = &shared;
        args[i].scene = i + 1;
        args[i].n = n;
        args[i].seed = (unsigned int)time(NULL) ^
            ((unsigned int)(i + 1) * 2654435761u);

        err = pthread_create(&threads[i], NULL, worker, &args[i]);
        if (err != 0) {
            fprintf(stderr, "pthread_create (scena %d): %s\n", i + 1, strerror(err));
            break;
        }
        created++;
    }

    // Przy bledzie tworzenia scen prosimy watek sygnalowy o STOP,
    // aby nie czekac na reczne Ctrl+C i bezpiecznie skonczyc prace.
    if (created != scenes)
        pthread_kill(signal_thread, SIGINT);

    // Gdy wszystkie sceny skoncza n utworow, NADAL czekamy na SIGINT.
    for (int i = 0; i < created; i++) {
        err = pthread_join(threads[i], NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_join (scena %d): %s\n", i + 1, strerror(err));
            // Nie wolno zwolnic danych, jesli watek mogl nadal dzialac.
            return 1;
        }
    }

    err = pthread_join(signal_thread, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_join (sygnaly): %s\n", strerror(err));
        return 1;
    }

    puts("Koncert zakonczony.");
    result = (created == scenes) ? 0 : 1;

cleanup_arrays:
    free(args);
    free(threads);
cleanup_taylor:
    pthread_mutex_destroy(&shared.taylor_mutex);
cleanup_state:
    pthread_mutex_destroy(&shared.state_mutex);
cleanup_songs:
    for (int i = 0; i < initialized; i++)
        pthread_mutex_destroy(&songs[i].mutex);
    free(songs);
    // Brak potwierdzonego API do zwalniania dyskografii prowadzacego.
    return result;
}
