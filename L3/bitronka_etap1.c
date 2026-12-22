#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// ETAP 1: M watkow pracownikow + pthread_join, bez tablicy produktow.
typedef struct {
    int id;
} WorkerArgs;

void *worker(void *ptr) {
    WorkerArgs *a = ptr;
    printf("Worker %d: Reporting for the night shift!\n", a->id);
    return NULL;
}

// N: 8..256, M: 1..16. Funkcja odrzuca m.in. "abc" oraz "10x".
int parse_args(int argc, char **argv, int *n, int *m) {
    if (argc != 3) {
        fprintf(stderr, "Uzycie: %s <N:8..256> <M:1..16>\n", argv[0]);
        return -1;
    }
    char *end_n = NULL, *end_m = NULL;
    errno = 0;
    long value_n = strtol(argv[1], &end_n, 10);
    if (errno == ERANGE || end_n == argv[1] || *end_n != '\0' ||
        value_n < 8 || value_n > 256) {
        fprintf(stderr, "N musi byc od 8 do 256\n");
        return -1;
    }
    errno = 0;
    long value_m = strtol(argv[2], &end_m, 10);
    if (errno == ERANGE || end_m == argv[2] || *end_m != '\0' ||
        value_m < 1 || value_m > 16) {
        fprintf(stderr, "M musi byc od 1 do 16\n");
        return -1;
    }
    *n = (int)value_n;
    *m = (int)value_m;
    return 0;
}

int main(int argc, char **argv) {
    int n = 0, m = 0;
    if (parse_args(argc, argv, &n, &m) != 0)
        return EXIT_FAILURE;
    (void)n; // Tablica N pojawi sie dopiero w etapie 2.

    pthread_t *threads = malloc((size_t)m * sizeof(*threads));
    WorkerArgs *args = malloc((size_t)m * sizeof(*args));
    if (!threads || !args) {
        perror("malloc");
        free(threads);
        free(args);
        return EXIT_FAILURE;
    }

    int created = 0;
    for (int i = 0; i < m; ++i) {
        args[i].id = i;
        int err = pthread_create(&threads[i], NULL, worker, &args[i]);
        if (err != 0) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            break;
        }
        ++created;
    }

    int ok = (created == m);
    for (int i = 0; i < created; ++i) {
        int err = pthread_join(threads[i], NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_join: %s\n", strerror(err));
            ok = 0;
        }
    }
    free(args);
    free(threads);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
