#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <unistd.h>

// BITRONKA: ETAPY 1-4. Brak zmiennych globalnych/statycznych.

// Wspolne polki. Mutex locks[i] chroni wartosc shelves[i].
typedef struct {
    int n;
    int *shelves;
    pthread_mutex_t *locks;
    int stop;
    pthread_mutex_t stop_mutex;
} Shared;

typedef struct {
    int id;
    unsigned int seed;
    Shared *shared;
} WorkerArgs;

// Prosty zamiennik funkcji shuffle z zadania (Fisher-Yates).
// Wywoluj tylko przed startem pracownikow ALBO gdy trzymasz wszystkie mutexy.
void shuffle(int *tab, int n, unsigned int *seed) {
    for (int i = n - 1; i > 0; --i) {
        int j = (int)(rand_r(seed) % (unsigned)(i + 1));
        int tmp = tab[i];
        tab[i] = tab[j];
        tab[j] = tmp;
    }
}

void sleep_ms(long milliseconds) {
    struct timespec req = {
        .tv_sec = milliseconds / 1000,
        .tv_nsec = (milliseconds % 1000) * 1000000L
    };
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
        // Powtorz przerwane spanie.
    }
}

// Przy blokowaniu wielu mutexow zawsze zachowujemy rosnaca kolejnosc.
void lock_all(Shared *s) {
    for (int i = 0; i < s->n; ++i)
        pthread_mutex_lock(&s->locks[i]);
}

void unlock_all(Shared *s) {
    for (int i = s->n - 1; i >= 0; --i)
        pthread_mutex_unlock(&s->locks[i]);
}

void print_shelves(Shared *s, const char *label) {
    lock_all(s);
    printf("%s: ", label);
    for (int i = 0; i < s->n; ++i)
        printf("%d%s", s->shelves[i], (i + 1 == s->n) ? "" : " ");
    printf("\n");
    fflush(stdout);
    unlock_all(s);
}

void set_stop(Shared *s) {
    pthread_mutex_lock(&s->stop_mutex);
    s->stop = 1;
    pthread_mutex_unlock(&s->stop_mutex);
}

int should_stop(Shared *s) {
    pthread_mutex_lock(&s->stop_mutex);
    int value = s->stop;
    pthread_mutex_unlock(&s->stop_mutex);
    return value;
}

int init_shared(Shared *s, int n) {
    s->n = n;
    s->shelves = malloc((size_t)n * sizeof(*s->shelves));
    s->locks = malloc((size_t)n * sizeof(*s->locks));
    if (!s->shelves || !s->locks) {
        perror("malloc");
        free(s->shelves);
        free(s->locks);
        return -1;
    }
    int initialized = 0;
    for (int i = 0; i < n; ++i) {
        int err = pthread_mutex_init(&s->locks[i], NULL);
        if (err) {
            fprintf(stderr, "pthread_mutex_init: %s\n", strerror(err));
            for (int j = 0; j < initialized; ++j)
                pthread_mutex_destroy(&s->locks[j]);
            free(s->shelves);
            free(s->locks);
            return -1;
        }
        ++initialized;
        s->shelves[i] = i + 1;
    }
    s->stop = 0;
    int err = pthread_mutex_init(&s->stop_mutex, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_mutex_init(stop): %s\n", strerror(err));
        for (int i = 0; i < n; ++i)
            pthread_mutex_destroy(&s->locks[i]);
        free(s->shelves);
        free(s->locks);
        return -1;
    }
    return 0;
}

void destroy_shared(Shared *s) {
    pthread_mutex_destroy(&s->stop_mutex);
    for (int i = 0; i < s->n; ++i)
        pthread_mutex_destroy(&s->locks[i]);
    free(s->shelves);
    free(s->locks);
}

void *worker(void *ptr) {
    WorkerArgs *a = ptr;
    Shared *s = a->shared;
    printf("Worker %d: Reporting for the night shift!\n", a->id);
    // SIGUSR2: watek daje sie anulowac tylko poza sekcja krytyczna.
    pthread_setcanceltype(PTHREAD_CANCEL_DEFERRED, NULL);


    while (1) {
        if (should_stop(s))
            break;
        int i = (int)(rand_r(&a->seed) % (unsigned)s->n);
        int j = (int)(rand_r(&a->seed) % (unsigned)(s->n - 1));
        if (j >= i)
            ++j; // na pewno dwa rozne indeksy
        if (i > j) {
            int tmp = i;
            i = j;
            j = tmp;
        }

        // Po pierwsze czekamy 100 ms bez trzymania mutexow.
        sleep_ms(100);
        if (should_stop(s))
            break;
        int previous_state;
        pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &previous_state);

        // Dwa mutexy, ZAWSZE od mniejszego indeksu do wiekszego.
        pthread_mutex_lock(&s->locks[i]);
        pthread_mutex_lock(&s->locks[j]);

        if (s->shelves[i] > s->shelves[j]) {
            int tmp = s->shelves[i];
            s->shelves[i] = s->shelves[j];
            sleep_ms(50); // celowo podczas zamiany, pod oboma mutexami
            s->shelves[j] = tmp;
        }

        pthread_mutex_unlock(&s->locks[j]);
        pthread_mutex_unlock(&s->locks[i]);
        pthread_setcancelstate(previous_state, NULL);
        pthread_testcancel(); // bezpieczny punkt anulowania

    }
    return NULL;
}

// Oddzielny watek odbiera SIGINT, SIGALRM, SIGUSR1 i SIGUSR2.
typedef struct {
    Shared *shared;
    pthread_t *threads;
    int m;
    unsigned int seed;
    sigset_t set;
} SignalArgs;

void *signal_worker(void *ptr) {
    SignalArgs *a = ptr;
    // Indeksy pracownikow, ktorym jeszcze nie wyslano anulowania.
    // M <= 16, wiec ta niewielka tablica miesci sie na stosie.
    int available[16];
    for (int i = 0; i < a->m; ++i)
        available[i] = i;
    int count = a->m;

    alarm(1); // pierwszy alarm ustawia watek sygnalowy
    while (1) {
        int signum = 0;
        int err = sigwait(&a->set, &signum);
        if (err != 0) {
            fprintf(stderr, "sigwait: %s\n", strerror(err));
            set_stop(a->shared);
            break;
        }
        if (signum == SIGINT) {
            printf("SIGINT: zatrzymujemy pracownikow.\n");
            set_stop(a->shared);
            break;
        }
        if (signum == SIGALRM) {
            print_shelves(a->shared, "SIGALRM");
            alarm(1); // alarm jest jednorazowy
        } else if (signum == SIGUSR1) {
            // Tasowanie wymaga blokady CALEJ tablicy.
            lock_all(a->shared);
            shuffle(a->shared->shelves, a->shared->n, &a->seed);
            unlock_all(a->shared);
            printf("SIGUSR1: polki przetasowane.\n");
        } else if (signum == SIGUSR2 && count > 0) {
            int pick = (int)(rand_r(&a->seed) % (unsigned)count);
            int id = available[pick];
            err = pthread_cancel(a->threads[id]);
            if (err == 0) {
                // Nie losujemy tego samego pracownika ponownie.
                available[pick] = available[count - 1];
                --count;
                printf("SIGUSR2: anulowanie pracownika %d (%d pozostalo).\n",
                       id, count);
                if (count == 0) {
                    printf("Wszyscy pracownicy otrzymali anulowanie.\n");
                    break;
                }
            } else {
                fprintf(stderr, "pthread_cancel: %s\n", strerror(err));
            }
        }
    }
    alarm(0);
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

    // Maskowanie przed pthread_create: wszystkie watki dziedzicza maske.
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGALRM);
    sigaddset(&set, SIGUSR1);
    sigaddset(&set, SIGUSR2);
    int mask_err = pthread_sigmask(SIG_BLOCK, &set, NULL);
    if (mask_err) {
        fprintf(stderr, "pthread_sigmask: %s\n", strerror(mask_err));
        return EXIT_FAILURE;
    }

    Shared s;
    if (init_shared(&s, n) != 0)
        return EXIT_FAILURE;

    // Na poczatku N produktow 1..N; tasowanie przed startem watkow.
    unsigned int seed = (unsigned int)time(NULL);
    shuffle(s.shelves, n, &seed);
    print_shelves(&s, "Poczatek");

    pthread_t *threads = malloc((size_t)m * sizeof(*threads));
    WorkerArgs *args = malloc((size_t)m * sizeof(*args));
    if (!threads || !args) {
        perror("malloc");
        free(threads);
        free(args);
        destroy_shared(&s);
        return EXIT_FAILURE;
    }

    int created = 0;
    for (int i = 0; i < m; ++i) {
        args[i].id = i;
        args[i].shared = &s;
        args[i].seed = seed ^ (unsigned)(i + 1) * 2654435761u;
        int err = pthread_create(&threads[i], NULL, worker, &args[i]);
        if (err) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            break;
        }
        ++created;
    }

    int ok = created == m;
    // Watek sygnalowy czeka do SIGINT lub anulowania wszystkich przez SIGUSR2.
    if (created == m) {
        SignalArgs sigargs = {
            .shared = &s,
            .threads = threads,
            .m = m,
            .seed = seed ^ 0x9E3779B9u,
            .set = set
        };
        pthread_t signal_tid;
        int err = pthread_create(&signal_tid, NULL, signal_worker, &sigargs);
        if (err != 0) {
            fprintf(stderr, "pthread_create(signal): %s\n", strerror(err));
            set_stop(&s);
            ok = 0;
        } else {
            err = pthread_join(signal_tid, NULL);
            if (err != 0) {
                fprintf(stderr, "pthread_join(signal): %s\n", strerror(err));
                ok = 0;
            }
        }
    } else {
        set_stop(&s); // awaryjne zamkniecie po bledzie tworzenia
    }

    for (int i = 0; i < created; ++i) {
        void *result = NULL;
        int err = pthread_join(threads[i], &result);
        if (err != 0) {
            fprintf(stderr, "pthread_join: %s\n", strerror(err));
            ok = 0;
        } else if (result == PTHREAD_CANCELED) {
            printf("Worker %d: anulowany.\n", i);
        }
    }
    print_shelves(&s, "Koniec  ");
    free(args);
    free(threads);
    destroy_shared(&s);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
