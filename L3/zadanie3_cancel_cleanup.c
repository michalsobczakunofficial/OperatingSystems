#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    int years[4]; // 0,1,2 - studenci na roku; 3 - absolwenci
    pthread_mutex_t mutex;
} Shared;

typedef struct {
    int id;
    int year;
    Shared *shared;
} Args;

// Wykonywane przy anulowaniu oraz przy normalnym koncu kazdego roku.
static void leave_year(void *arg) {
    Args *a = arg;
    pthread_mutex_lock(&a->shared->mutex);
    a->shared->years[a->year]--;
    pthread_mutex_unlock(&a->shared->mutex);
}

static void *student(void *arg) {
    Args *a = arg;
    const struct timespec one_second = {1, 0};

    pthread_setcanceltype(PTHREAD_CANCEL_DEFERRED, NULL);
    for (int year = 0; year < 3; year++) {
        a->year = year;
        pthread_mutex_lock(&a->shared->mutex);
        a->shared->years[year]++;
        pthread_mutex_unlock(&a->shared->mutex);

        // push/pop musza znajdowac sie w tym samym bloku leksykalnym.
        pthread_cleanup_push(leave_year, a);
        nanosleep(&one_second, NULL);  // punkt anulowania
        pthread_cleanup_pop(1);       // 1 = wykonaj leave_year rowniez normalnie
    }

    pthread_mutex_lock(&a->shared->mutex);
    a->shared->years[3]++;
    pthread_mutex_unlock(&a->shared->mutex);
    return NULL;
}

static int parse_students(const char *text) {
    char *end = NULL;
    errno = 0;
    long v = strtol(text, &end, 10);
    if (errno || end == text || *end != '\0' || v < 1 || v > 100)
        return -1;
    return (int)v;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Uzycie: %s <liczba_studentow>\n", argv[0]);
        return 1;
    }
    int n = parse_students(argv[1]);
    if (n < 1) {
        fprintf(stderr, "Podaj liczbe studentow od 1 do 100\n");
        return 1;
    }

    Shared s = {.years = {0}, .mutex = PTHREAD_MUTEX_INITIALIZER};
    pthread_t *threads = calloc((size_t)n, sizeof(*threads));
    Args *args = calloc((size_t)n, sizeof(*args));
    if (!threads || !args) {
        perror("calloc");
        free(threads);
        free(args);
        pthread_mutex_destroy(&s.mutex);
        return 1;
    }

    int created = 0;
    for (int i = 0; i < n; i++) {
        args[i].id = i;
        args[i].shared = &s;
        int err = pthread_create(&threads[i], NULL, student, &args[i]);
        if (err) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            break;
        }
        created++;
    }

    int status = created == n ? 0 : 1;
    if (status) {
        // Nie powstaly wszystkie watki: anulujemy te, ktore wystartowaly.
        for (int i = 0; i < created; i++)
            pthread_cancel(threads[i]);
    } else {
        printf("Wystartowalo %d studentow.\n", n);
        puts("Po 1.5 s skreslam polowe.");
        const struct timespec delay = {1, 500000000L};
        nanosleep(&delay, NULL);
        for (int i = 0; i < n / 2; i++) {
            int err = pthread_cancel(threads[i]);
            if (err) {
                fprintf(stderr, "pthread_cancel: %s\n", strerror(err));
                status = 1;
            }
        }
    }

    int canceled = 0;
    for (int i = 0; i < created; i++) {
        void *result = NULL;
        int err = pthread_join(threads[i], &result);
        if (err) {
            fprintf(stderr, "pthread_join: %s\n", strerror(err));
            status = 1;
        } else if (result == PTHREAD_CANCELED) {
            canceled++;
        }
    }

    printf("Anulowanych: %d\n", canceled);
    printf("Rok 1: %d\nRok 2: %d\nRok 3: %d\nInzynierowie: %d\n",
           s.years[0], s.years[1], s.years[2], s.years[3]);

    pthread_mutex_destroy(&s.mutex);
    free(args);
    free(threads);
    return status;
}
