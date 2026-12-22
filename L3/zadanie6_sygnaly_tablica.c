#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    int n;
    int *tab;
    pthread_mutex_t *locks;    // Osobny mutex dla kazdego elementu
    pthread_mutex_t stop_lock; // Osobny mutex dla flagi STOP
    int stop;
} Shared;

typedef struct {
    int id;
    unsigned int seed;
    Shared *s;
} Args;

static int parse_number(const char *str, int min, int max) {
    char *end;
    errno = 0;
    long value = strtol(str, &end, 10);
    if (errno != 0 || str == end || *end != '\0' ||
        value < min || value > max)
        return -1;
    return (int)value;
}

static void lock_all(Shared *s) {
    for (int i = 0; i < s->n; i++)
        pthread_mutex_lock(&s->locks[i]);
}

static void unlock_all(Shared *s) {
    for (int i = s->n - 1; i >= 0; i--)
        pthread_mutex_unlock(&s->locks[i]);
}

static void print_array(Shared *s, const char *label) {
    lock_all(s);
    printf("%s: ", label);
    for (int i = 0; i < s->n; i++)
        printf("%d ", s->tab[i]);
    printf("\n");
    fflush(stdout);
    unlock_all(s);
}

static void shuffle_array(Shared *s, unsigned int *seed) {
    lock_all(s); // Cala operacja jest atomowa wzgledem pracownikow
    for (int i = s->n - 1; i > 0; i--) {
        int j = (int)(rand_r(seed) % (unsigned int)(i + 1));
        int tmp = s->tab[i];
        s->tab[i] = s->tab[j];
        s->tab[j] = tmp;
    }
    unlock_all(s);
}

static void *worker(void *ptr) {
    Args *a = ptr;
    Shared *s = a->s;
    const struct timespec delay = {0, 100000000L}; // 100 ms

    while (1) {
        pthread_mutex_lock(&s->stop_lock);
        int stop = s->stop;
        pthread_mutex_unlock(&s->stop_lock);
        if (stop)
            break;

        int i = (int)(rand_r(&a->seed) % (unsigned int)s->n);
        int j = (int)(rand_r(&a->seed) % (unsigned int)(s->n - 1));
        if (j >= i)
            j++;
        if (i > j) {
            int tmp = i;
            i = j;
            j = tmp;
        }

        pthread_mutex_lock(&s->locks[i]);
        pthread_mutex_lock(&s->locks[j]);
        if (s->tab[i] > s->tab[j]) {
            int tmp = s->tab[i];
            s->tab[i] = s->tab[j];
            s->tab[j] = tmp;
        }
        pthread_mutex_unlock(&s->locks[j]);
        pthread_mutex_unlock(&s->locks[i]);

        nanosleep(&delay, NULL);
    }
    printf("Watek %d zakonczyl prace\n", a->id);
    return NULL;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Uzycie: %s <N:2..256> <M:1..16>\n", argv[0]);
        return 1;
    }
    int n = parse_number(argv[1], 2, 256);
    int m = parse_number(argv[2], 1, 16);
    if (n < 0 || m < 0) {
        fprintf(stderr, "Niepoprawne argumenty: N=2..256, M=1..16\n");
        return 1;
    }

    // WAZNE: maskujemy sygnaly ZANIM powstana watki.
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGUSR1);
    sigaddset(&signals, SIGUSR2);
    sigaddset(&signals, SIGALRM);
    int err = pthread_sigmask(SIG_BLOCK, &signals, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_sigmask: %s\n", strerror(err));
        return 1;
    }

    Shared s = {.n = n, .tab = NULL, .locks = NULL, .stop = 0};
    pthread_t *threads = calloc((size_t)m, sizeof(*threads));
    Args *args = calloc((size_t)m, sizeof(*args));
    s.tab = malloc((size_t)n * sizeof(*s.tab));
    s.locks = malloc((size_t)n * sizeof(*s.locks));
    if (!threads || !args || !s.tab || !s.locks) {
        perror("malloc/calloc");
        free(threads); free(args); free(s.tab); free(s.locks);
        return 1;
    }

    err = pthread_mutex_init(&s.stop_lock, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_mutex_init: %s\n", strerror(err));
        free(threads); free(args); free(s.tab); free(s.locks);
        return 1;
    }
    int initialized = 0;
    int status = 1;
    for (int i = 0; i < n; i++) {
        err = pthread_mutex_init(&s.locks[i], NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_mutex_init: %s\n", strerror(err));
            goto clean;
        }
        initialized++;
        s.tab[i] = i;
    }

    unsigned int seed = (unsigned int)time(NULL);
    shuffle_array(&s, &seed);
    print_array(&s, "Start");

    int created = 0;
    for (int i = 0; i < m; i++) {
        args[i].id = i;
        args[i].s = &s;
        args[i].seed = seed ^ ((unsigned int)(i + 1) * 2654435761u);
        err = pthread_create(&threads[i], NULL, worker, &args[i]);
        if (err != 0) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            break;
        }
        created++;
    }
    status = (created == m) ? 0 : 1;

    if (status == 0) {
        printf("PID=%ld | SIGUSR1: wypisz | SIGUSR2: tasuj | Ctrl+C: koniec\n",
               (long)getpid());
        alarm(1); // Co sekunde: SIGALRM (ponawiamy po odebraniu)
        while (1) {
            int signum = 0;
            err = sigwait(&signals, &signum);
            if (err != 0) {
                fprintf(stderr, "sigwait: %s\n", strerror(err));
                status = 1;
                break;
            }
            if (signum == SIGINT) {
                printf("Otrzymano Ctrl+C. Zatrzymuje watki...\n");
                break;
            } else if (signum == SIGUSR1) {
                print_array(&s, "SIGUSR1");
            } else if (signum == SIGUSR2) {
                shuffle_array(&s, &seed);
                print_array(&s, "SIGUSR2 (po tasowaniu)");
            } else if (signum == SIGALRM) {
                print_array(&s, "SIGALRM (co sekunde)");
                alarm(1);
            }
        }
        alarm(0);
    }

    pthread_mutex_lock(&s.stop_lock);
    s.stop = 1;
    pthread_mutex_unlock(&s.stop_lock);
    for (int i = 0; i < created; i++)
        pthread_join(threads[i], NULL);
    print_array(&s, "Koniec");

clean:
    for (int i = 0; i < initialized; i++)
        pthread_mutex_destroy(&s.locks[i]);
    pthread_mutex_destroy(&s.stop_lock);
    free(s.locks); free(s.tab); free(args); free(threads);
    return initialized == n ? status : 1;
}
