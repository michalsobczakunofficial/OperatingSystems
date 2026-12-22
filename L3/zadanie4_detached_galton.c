#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BINS 11

typedef struct {
    int remaining;
    int active;
    int bins[BINS];
    pthread_mutex_t mutex;
} Shared;

typedef struct {
    int id;
    unsigned int seed;
    Shared *shared;
} Args;

static void *worker(void *arg) {
    Args *a = arg;
    Shared *s = a->shared;

    while (1) {
        pthread_mutex_lock(&s->mutex);
        if (s->remaining == 0) {
            pthread_mutex_unlock(&s->mutex);
            break;
        }
        s->remaining--;
        pthread_mutex_unlock(&s->mutex);

        int bin = 0;
        for (int i = 0; i < BINS - 1; i++)
            bin += (int)(rand_r(&a->seed) % 2);

        pthread_mutex_lock(&s->mutex);
        s->bins[bin]++;
        pthread_mutex_unlock(&s->mutex);
    }

    // OSTATNIE uzycie s, mutexu i argumentow tego watku.
    pthread_mutex_lock(&s->mutex);
    s->active--;
    pthread_mutex_unlock(&s->mutex);
    return NULL;
}

static int parse_int(const char *text, int min, int max) {
    char *end = NULL;
    errno = 0;
    long v = strtol(text, &end, 10);
    if (errno || text == end || *end != '\0' || v < min || v > max)
        return -1;
    return (int)v;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Uzycie: %s <watki> <kulki>\n", argv[0]);
        return 1;
    }
    int k = parse_int(argv[1], 1, 100);
    int n = parse_int(argv[2], 1, 10000000);
    if (k < 1 || n < 1) {
        fprintf(stderr, "Podaj 1..100 watkow i 1..10000000 kulek\n");
        return 1;
    }

    Shared s = {.remaining = n, .active = 0,
                .bins = {0}, .mutex = PTHREAD_MUTEX_INITIALIZER};
    Args *args = calloc((size_t)k, sizeof(*args));
    if (!args) {
        perror("calloc");
        pthread_mutex_destroy(&s.mutex);
        return 1;
    }

    pthread_attr_t attr;
    int err = pthread_attr_init(&attr);
    if (err) {
        fprintf(stderr, "pthread_attr_init: %s\n", strerror(err));
        free(args);
        pthread_mutex_destroy(&s.mutex);
        return 1;
    }
    err = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (err) {
        fprintf(stderr, "pthread_attr_setdetachstate: %s\n", strerror(err));
        pthread_attr_destroy(&attr);
        free(args);
        pthread_mutex_destroy(&s.mutex);
        return 1;
    }

    unsigned int seed = (unsigned int)time(NULL);
    int created = 0;
    for (int i = 0; i < k; i++) {
        args[i].id = i;
        args[i].shared = &s;
        args[i].seed = seed ^ ((unsigned int)(i + 1) * 2654435761u);

        // Liczymy watek PRZED create, aby uniknac race condition.
        pthread_mutex_lock(&s.mutex);
        s.active++;
        pthread_mutex_unlock(&s.mutex);

        pthread_t tid;
        err = pthread_create(&tid, &attr, worker, &args[i]);
        if (err) {
            pthread_mutex_lock(&s.mutex);
            s.active--; // Watek nie powstal.
            pthread_mutex_unlock(&s.mutex);
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            break;
        }
        created++;
    }
    pthread_attr_destroy(&attr);
    printf("Utworzono %d watkow detached.\n", created);

    // Detached: NIE WOLNO robic pthread_join.
    const struct timespec pause = {0, 10000000L};
    while (1) {
        pthread_mutex_lock(&s.mutex);
        int active = s.active;
        pthread_mutex_unlock(&s.mutex);
        if (!active)
            break;
        nanosleep(&pause, NULL);
    }

    int status = created == k ? 0 : 1;
    if (!status) {
        int sum = 0;
        double weighted = 0.0;
        puts("Pojemniki:");
        for (int i = 0; i < BINS; i++) {
            printf("%d: %d\n", i, s.bins[i]);
            sum += s.bins[i];
            weighted += (double)i * s.bins[i];
        }
        printf("Suma kulek: %d\n", sum);
        printf("Sredni numer pojemnika: %.2f\n", weighted / sum);
    }

    free(args);
    pthread_mutex_destroy(&s.mutex);
    return status;
}
