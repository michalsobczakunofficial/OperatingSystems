#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BUFFER_SIZE 8
#define WAIT_NS 5000000L        // 5 ms: czekanie na miejsce/dane
#define FRAME_NS 33333334LL    // co najmniej 33.333334 ms: maks. 30 FPS

typedef struct {
    unsigned long number;
    int value;
} Frame;

typedef struct {
    Frame *data[BUFFER_SIZE];
    int head;                  // indeks kolejnego ZAPISU
    int tail;                  // indeks kolejnego ODCZYTU
    int count;
    pthread_mutex_t mutex;
} Buffer;

typedef struct {
    Buffer decoded;           // dekoder -> transformator
    Buffer transformed;       // transformator -> wyswietlacz
    int stop;
    pthread_mutex_t stop_mutex;
} Shared;

static void sleep_ns(long long nanoseconds) {
    struct timespec req = {
        .tv_sec = (time_t)(nanoseconds / 1000000000LL),
        .tv_nsec = (long)(nanoseconds % 1000000000LL)
    };
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
        // Powtorz sen, jezeli przerwal go sygnal.
    }
}

static int should_stop(Shared *s) {
    pthread_mutex_lock(&s->stop_mutex);
    int result = s->stop;
    pthread_mutex_unlock(&s->stop_mutex);
    return result;
}

static void request_stop(Shared *s) {
    pthread_mutex_lock(&s->stop_mutex);
    s->stop = 1;
    pthread_mutex_unlock(&s->stop_mutex);
}

// Zwraca 1, gdy wstawiono, 0 po sygnale STOP.
static int buffer_push(Buffer *b, Shared *s, Frame *frame) {
    while (!should_stop(s)) {
        pthread_mutex_lock(&b->mutex);

        if (b->count < BUFFER_SIZE) {
            b->data[b->head] = frame;
            b->head = (b->head + 1) % BUFFER_SIZE;
            b->count++;
            pthread_mutex_unlock(&b->mutex);
            return 1;
        }

        pthread_mutex_unlock(&b->mutex);
        sleep_ns(WAIT_NS); // NIGDY nie spimy z zajetym mutexem
    }
    return 0;
}

// Zwraca wskaznik do klatki lub NULL po sygnale STOP.
static Frame *buffer_pop(Buffer *b, Shared *s) {
    while (!should_stop(s)) {
        pthread_mutex_lock(&b->mutex);

        if (b->count > 0) {
            Frame *frame = b->data[b->tail];
            b->data[b->tail] = NULL;
            b->tail = (b->tail + 1) % BUFFER_SIZE;
            b->count--;
            pthread_mutex_unlock(&b->mutex);
            return frame;
        }

        pthread_mutex_unlock(&b->mutex);
        sleep_ns(WAIT_NS);
    }
    return NULL;
}

// Symulujemy funkcje z zadania z odtwarzaczem.
static Frame *decode_frame(unsigned long number) {
    Frame *f = malloc(sizeof(*f));
    if (!f) return NULL;
    f->number = number;
    f->value = (int)(number % 1000UL);
    sleep_ns(20000000L); // 20 ms dekodowania
    return f;
}

static void transform_frame(Frame *f) {
    f->value = f->value * 2 + 1;
    sleep_ns(4000000L); // 4 ms transformacji
}

static void display_frame(const Frame *f) {
    // Nie zalewamy terminala: pokazujemy jedna klatke na 30.
    if (f->number % 30UL == 0)
        printf("Wyswietlam klatke %lu (wartosc=%d)\n",
               f->number, f->value);
}

static void *decoder(void *arg) {
    Shared *s = arg;
    for (unsigned long number = 0; !should_stop(s); ++number) {
        Frame *f = decode_frame(number);
        if (!f) {
            fprintf(stderr, "Brak pamieci na klatke\n");
            request_stop(s);
            break;
        }
        if (!buffer_push(&s->decoded, s, f)) {
            free(f); // STOP: nie zostawiamy zgubionej klatki
            break;
        }
    }
    return NULL;
}

static void *transformer(void *arg) {
    Shared *s = arg;
    while (!should_stop(s)) {
        Frame *f = buffer_pop(&s->decoded, s);
        if (!f) break;
        transform_frame(f);
        if (!buffer_push(&s->transformed, s, f)) {
            free(f);
            break;
        }
    }
    return NULL;
}

static void *displayer(void *arg) {
    Shared *s = arg;
    struct timespec last = {0, 0};
    int first = 1;

    while (!should_stop(s)) {
        Frame *f = buffer_pop(&s->transformed, s);
        if (!f) break;

        if (!first) {
            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            long long elapsed =
                ((long long)now.tv_sec - last.tv_sec) * 1000000000LL +
                ((long long)now.tv_nsec - last.tv_nsec);
            if (elapsed < FRAME_NS)
                sleep_ns(FRAME_NS - elapsed);
        }

        clock_gettime(CLOCK_MONOTONIC, &last);
        first = 0;
        display_frame(f);
        free(f); // Kazda wyswietlona klatka jest zwalniana
    }
    return NULL;
}

// Wywolywane PO pthread_join: nikt juz nie uzywa buforow.
static int clear_buffer(Buffer *b) {
    int freed = 0;
    while (b->count > 0) {
        free(b->data[b->tail]);
        b->data[b->tail] = NULL;
        b->tail = (b->tail + 1) % BUFFER_SIZE;
        b->count--;
        freed++;
    }
    return freed;
}

int main(void) {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);

    // Wazne: maskujemy SIGINT PRZED pthread_create.
    int err = pthread_sigmask(SIG_BLOCK, &set, NULL);
    if (err) {
        fprintf(stderr, "pthread_sigmask: %s\n", strerror(err));
        return EXIT_FAILURE;
    }

    Shared s = {
        .decoded = {.mutex = PTHREAD_MUTEX_INITIALIZER},
        .transformed = {.mutex = PTHREAD_MUTEX_INITIALIZER},
        .stop_mutex = PTHREAD_MUTEX_INITIALIZER
    };

    pthread_t threads[3];
    void *(*functions[3])(void *) = {decoder, transformer, displayer};
    int created = 0;
    int status = EXIT_SUCCESS;

    for (int i = 0; i < 3; i++) {
        err = pthread_create(&threads[i], NULL, functions[i], &s);
        if (err) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            status = EXIT_FAILURE;
            break;
        }
        created++;
    }

    if (created == 3) {
        printf("3 watki pracuja. Nacisnij Ctrl+C, by zakonczyc.\n");
        fflush(stdout);
        int received;
        err = sigwait(&set, &received);
        if (err) {
            fprintf(stderr, "sigwait: %s\n", strerror(err));
            status = EXIT_FAILURE;
        } else {
            printf("Otrzymano SIGINT. Zatrzymuje watki...\n");
        }
    }

    request_stop(&s);
    for (int i = 0; i < created; i++) {
        err = pthread_join(threads[i], NULL);
        if (err) {
            fprintf(stderr, "pthread_join: %s\n", strerror(err));
            status = EXIT_FAILURE;
        }
    }

    int leftover = clear_buffer(&s.decoded) + clear_buffer(&s.transformed);
    printf("Zakonczono. Zwolniono %d niewyswietlonych klatek.\n", leftover);

    pthread_mutex_destroy(&s.decoded.mutex);
    pthread_mutex_destroy(&s.transformed.mutex);
    pthread_mutex_destroy(&s.stop_mutex);
    return status;
}
