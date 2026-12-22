#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    int counter;
    int stop;
    pthread_mutex_t mutex;
} Shared;

typedef struct {
    int id;
    Shared *shared;
} Args;

static void *worker(void *arg) {
    Args *a = arg;
    Shared *s = a->shared;
    const struct timespec delay = {0, 100000000L};

    while (1) {
        pthread_mutex_lock(&s->mutex);
        if (s->stop) {
            pthread_mutex_unlock(&s->mutex);
            break;
        }
        s->counter++;
        pthread_mutex_unlock(&s->mutex);
        nanosleep(&delay, NULL);
    }
    printf("Watek %d zakonczyl prace\n", a->id);
    return NULL;
}

static int parse_threads(const char *text) {
    char *end = NULL;
    errno = 0;
    long v = strtol(text, &end, 10);
    if (errno || text == end || *end != '\0' || v < 1 || v > 1000)
        return -1;
    return (int)v;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Uzycie: %s <liczba_watkow>\n", argv[0]);
        return 1;
    }
    int n = parse_threads(argv[1]);
    if (n < 1) {
        fprintf(stderr, "Podaj liczbe watkow od 1 do 1000\n");
        return 1;
    }

    // Maskowanie musi nastapic PRZED pthread_create.
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    int err = pthread_sigmask(SIG_BLOCK, &set, NULL);
    if (err) {
        fprintf(stderr, "pthread_sigmask: %s\n", strerror(err));
        return 1;
    }

    Shared s = {.counter = 0, .stop = 0, .mutex = PTHREAD_MUTEX_INITIALIZER};
    pthread_t *threads = malloc((size_t)n * sizeof(*threads));
    Args *args = malloc((size_t)n * sizeof(*args));
    if (!threads || !args) {
        perror("malloc");
        free(threads);
        free(args);
        pthread_mutex_destroy(&s.mutex);
        return 1;
    }

    int created = 0;
    for (int i = 0; i < n; i++) {
        args[i].id = i;
        args[i].shared = &s;
        err = pthread_create(&threads[i], NULL, worker, &args[i]);
        if (err) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            break;
        }
        created++;
    }

    int status = created == n ? 0 : 1;
    printf("Utworzono %d watkow\n", created);
    if (!status) {
        puts("Program pracuje... Ctrl+C aby zakonczyc");
        fflush(stdout);
        int signal_number = 0;
        err = sigwait(&set, &signal_number);
        if (err) {
            fprintf(stderr, "sigwait: %s\n", strerror(err));
            status = 1;
        } else {
            puts("Otrzymano SIGINT!");
        }
    }

    puts("Zatrzymywanie watkow...");
    pthread_mutex_lock(&s.mutex);
    s.stop = 1;
    pthread_mutex_unlock(&s.mutex);
    for (int i = 0; i < created; i++) {
        err = pthread_join(threads[i], NULL);
        if (err) {
            fprintf(stderr, "pthread_join: %s\n", strerror(err));
            status = 1;
        }
    }

    printf("Koncowy licznik: %d\n", s.counter);
    pthread_mutex_destroy(&s.mutex);
    free(args);
    free(threads);
    return status;
}
