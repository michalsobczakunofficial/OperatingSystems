#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int *counter;
    pthread_mutex_t *mutex;
} Args;

static void *worker(void *arg) {
    Args *a = arg;
    for (int i = 0; i < 1000; i++) {
        pthread_mutex_lock(a->mutex);
        ++(*a->counter);
        pthread_mutex_unlock(a->mutex);
    }
    return NULL;
}

static int parse_threads(const char *text) {
    char *end = NULL;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno || text == end || *end != '\0' || value < 1 || value > 10000)
        return -1;
    return (int)value;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Uzycie: %s <liczba_watkow>\n", argv[0]);
        return 1;
    }

    int n = parse_threads(argv[1]);
    if (n < 1) {
        fprintf(stderr, "Podaj liczbe watkow od 1 do 10000\n");
        return 1;
    }

    int counter = 0;
    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    pthread_t *threads = malloc((size_t)n * sizeof(*threads));
    Args *args = malloc((size_t)n * sizeof(*args));
    if (!threads || !args) {
        perror("malloc");
        free(threads);
        free(args);
        pthread_mutex_destroy(&mutex);
        return 1;
    }

    int created = 0;
    for (int i = 0; i < n; i++) {
        args[i].counter = &counter;
        args[i].mutex = &mutex;
        int err = pthread_create(&threads[i], NULL, worker, &args[i]);
        if (err) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            break;
        }
        created++;
    }

    int status = (created == n) ? 0 : 1;
    for (int i = 0; i < created; i++) {
        int err = pthread_join(threads[i], NULL);
        if (err) {
            fprintf(stderr, "pthread_join: %s\n", strerror(err));
            status = 1;
        }
    }

    if (!status)
        printf("Wynik: %d\n", counter);

    pthread_mutex_destroy(&mutex);
    free(args);
    free(threads);
    return status;
}
