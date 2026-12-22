#define _POSIX_C_SOURCE 200809L

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    int n;
    int *shelves;
    pthread_mutex_t *locks; // osobny mutex dla kazdej polki
} Shared;

typedef struct {
    int id;
    unsigned int seed;
    Shared *shared;
} Args;

// Bezpieczny odczyt calej tablicy, takze gdy watki pracuja.
void print_shelves(Shared *s, const char *label) {
    for (int i = 0; i < s->n; i++)
        pthread_mutex_lock(&s->locks[i]);

    printf("%s: ", label);
    for (int i = 0; i < s->n; i++)
        printf("%d ", s->shelves[i]);
    printf("\n");

    for (int i = s->n - 1; i >= 0; i--)
        pthread_mutex_unlock(&s->locks[i]);
}

void *worker(void *ptr) {
    Args *a = ptr;
    Shared *s = a->shared;
    const struct timespec wait100 = {0, 100000000L};
    const struct timespec wait50 = {0, 50000000L};

    printf("Worker %d: Reporting for the night shift!\n", a->id);

    for (int t = 0; t < 10; t++) {
        int i = (int)(rand_r(&a->seed) % (unsigned)s->n);
        int j = (int)(rand_r(&a->seed) % (unsigned)(s->n - 1));
        if (j >= i)
            j++; // i != j
        if (i > j) {
            int tmp = i;
            i = j;
            j = tmp;
        }

        nanosleep(&wait100, NULL);

        // ZAWSZE blokujemy mutex o mniejszym indeksie jako pierwszy.
        pthread_mutex_lock(&s->locks[i]);
        pthread_mutex_lock(&s->locks[j]);

        if (s->shelves[i] > s->shelves[j]) {
            int tmp = s->shelves[i];
            s->shelves[i] = s->shelves[j];
            nanosleep(&wait50, NULL); // celowo w sekcji krytycznej
            s->shelves[j] = tmp;
        }

        pthread_mutex_unlock(&s->locks[j]);
        pthread_mutex_unlock(&s->locks[i]);
    }

    return NULL;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Uzycie: %s <N:8..256> <M:1..16>\n", argv[0]);
        return 1;
    }

    char *end_n, *end_m;
    long n_value = strtol(argv[1], &end_n, 10);
    long m_value = strtol(argv[2], &end_m, 10);
    if (*argv[1] == '\0' || *argv[2] == '\0' ||
        *end_n != '\0' || *end_m != '\0' ||
        n_value < 8 || n_value > 256 ||
        m_value < 1 || m_value > 16) {
        fprintf(stderr, "N: 8..256, M: 1..16\n");
        return 1;
    }

    int n = (int)n_value;
    int m = (int)m_value;
    Shared s = {.n = n, .shelves = NULL, .locks = NULL};
    pthread_t *threads = malloc((size_t)m * sizeof(*threads));
    Args *args = malloc((size_t)m * sizeof(*args));
    s.shelves = malloc((size_t)n * sizeof(*s.shelves));
    s.locks = malloc((size_t)n * sizeof(*s.locks));
    if (!threads || !args || !s.shelves || !s.locks) {
        perror("malloc");
        free(threads); free(args); free(s.shelves); free(s.locks);
        return 1;
    }

    int initialized = 0;
    int result = 1;
    for (int i = 0; i < n; i++) {
        int err = pthread_mutex_init(&s.locks[i], NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_mutex_init: %s\n", strerror(err));
            goto cleanup;
        }
        initialized++;
        s.shelves[i] = i + 1;
    }

    // Tasowanie tylko w main, zanim rusza watki.
    unsigned int seed = (unsigned int)time(NULL);
    for (int i = n - 1; i > 0; i--) {
        int j = (int)(rand_r(&seed) % (unsigned)(i + 1));
        int tmp = s.shelves[i];
        s.shelves[i] = s.shelves[j];
        s.shelves[j] = tmp;
    }
    print_shelves(&s, "Przed praca");

    int created = 0;
    for (int i = 0; i < m; i++) {
        args[i].id = i;
        args[i].seed = seed ^ ((unsigned int)(i + 1) * 2654435761u);
        args[i].shared = &s;
        int err = pthread_create(&threads[i], NULL, worker, &args[i]);
        if (err != 0) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            break;
        }
        created++;
    }

    // Migawka w trakcie pracy: wszystkie mutexy na raz.
    const struct timespec wait400 = {0, 400000000L};
    nanosleep(&wait400, NULL);
    print_shelves(&s, "W trakcie ");

    for (int i = 0; i < created; i++)
        pthread_join(threads[i], NULL);
    print_shelves(&s, "Po pracy  ");

    result = (created == m) ? 0 : 1;
cleanup:
    for (int i = 0; i < initialized; i++)
        pthread_mutex_destroy(&s.locks[i]);
    free(s.locks);
    free(s.shelves);
    free(args);
    free(threads);
    return result;
}
