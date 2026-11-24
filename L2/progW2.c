#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#define DATA_SIZE (1024 * 1024 + 3)
#define BUFFER_SIZE 4096
#define INTERVAL_NS 10000000L
#define EXPIRATION_COUNT 20
#define NS_PER_SEC 1000000000L


/* =========================================
   FUNKCJE POMOCNICZE
   ========================================= */

static double now(clockid_t clock_id)
{
    struct timespec ts;

    if (clock_gettime(clock_id, &ts) == -1) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }

    return (double)ts.tv_sec +
           (double)ts.tv_nsec / NS_PER_SEC;
}


static double elapsed(clockid_t clock_id, double start)
{
    return now(clock_id) - start;
}


static int report_result(const char *name, int result)
{
    if (result != 0) {
        fprintf(stderr, " %s FAILED\n", name);
        return 1;
    }

    return 0;
}


static int remove_test_file(const char *path)
{
    if (unlink(path) == -1) {
        perror(path);
        return -1;
    }

    return 0;
}


struct timer_stats {
    double first_deadline;
    size_t count;
    size_t reads;
    double total_delay;
    double max_delay;
};


static void record_expirations(
    struct timer_stats *stats,
    uint64_t expirations,
    double received_at
)
{
    stats->reads++;

    for (uint64_t i = 0;
         i < expirations && stats->count < EXPIRATION_COUNT;
         ++i) {

        double deadline =
            stats->first_deadline +
            (double)stats->count * INTERVAL_NS / NS_PER_SEC;

        double delay = received_at - deadline;

        if (delay < 0.0) {
            delay = 0.0;
        }

        stats->total_delay += delay;

        if (delay > stats->max_delay) {
            stats->max_delay = delay;
        }

        stats->count++;
    }
}


/* =========================================
   STAGE1
   POSIX WRITE
   ========================================= */

int test_write(
    const char *path,
    const unsigned char *data,
    size_t size,
    size_t block_size
)
{
    double start = now(CLOCK_MONOTONIC);

    if (block_size == 0) {
        return -1;
    }

    int fd = open(
        path,
        O_WRONLY | O_CREAT | O_EXCL,
        0600
    );

    if (fd == -1) {
        perror("open (write)");
        return -1;
    }

    size_t written = 0;
    int result = 0;

    while (written < size) {

        size_t amount = size - written;

        if (amount > block_size) {
            amount = block_size;
        }

        ssize_t n = write(
            fd,
            data + written,
            amount
        );

        if (n > 0) {
            written += (size_t)n;
        }
        else if (n == -1 && errno == EINTR) {
            continue;
        }
        else {
            perror("write");
            result = -1;
            break;
        }
    }

    if (close(fd) == -1) {
        perror("close (write)");
        result = -1;
    }

    if (result == 0) {
        printf(
            " write  block=%-4zu %9.3f ms OK\n",
            block_size,
            elapsed(CLOCK_MONOTONIC, start) * 1000
        );
    }

    return result;
}


/* =========================================
   STAGE1
   POSIX READ
   ========================================= */

int test_read(
    const char *path,
    size_t size,
    size_t block_size
)
{
    double start = now(CLOCK_MONOTONIC);

    if (block_size == 0 || block_size > BUFFER_SIZE) {
        return -1;
    }

    int fd = open(path, O_RDONLY);

    if (fd == -1) {
        perror("open (read)");
        return -1;
    }

    unsigned char file_buf[BUFFER_SIZE];

    size_t pos = 0;
    int result = 0;

    for (;;) {

        ssize_t n = read(
            fd,
            file_buf,
            block_size
        );

        if (n > 0) {
            pos += (size_t)n;
        }
        else if (n == 0) {
            break;
        }
        else if (errno == EINTR) {
            continue;
        }
        else {
            perror("read");
            result = -1;
            break;
        }
    }

    if (pos != size) {
        result = -1;
    }

    if (close(fd) == -1) {
        perror("close (read)");
        result = -1;
    }

    if (result == 0) {
        printf(
            " read   block=%-4zu %9.3f ms OK\n",
            block_size,
            elapsed(CLOCK_MONOTONIC, start) * 1000
        );
    }

    return result;
}


/* =========================================
   STAGE2
   FWRITE
   ========================================= */

int test_fwrite(
    const char *path,
    const unsigned char *data,
    size_t size,
    size_t block_size
)
{
    double start = now(CLOCK_MONOTONIC);

    if (block_size == 0) {
        return -1;
    }

    FILE *file = fopen(path, "wb");

    if (file == NULL) {
        perror("fopen (fwrite)");
        return -1;
    }

    size_t written = 0;
    int result = 0;

    while (written < size) {

        size_t amount = size - written;

        if (amount > block_size) {
            amount = block_size;
        }

        size_t n = fwrite(
            data + written,
            1,
            amount,
            file
        );

        written += n;

        if (n != amount) {
            result = -1;
            break;
        }
    }

    if (fclose(file) == EOF) {
        perror("fclose (fwrite)");
        result = -1;
    }

    if (result == 0) {
        printf(
            " fwrite block=%-4zu %9.3f ms OK\n",
            block_size,
            elapsed(CLOCK_MONOTONIC, start) * 1000
        );
    }

    return result;
}


/* =========================================
   STAGE2
   FREAD
   ========================================= */

int test_fread(
    const char *path,
    size_t size,
    size_t block_size
)
{
    double start = now(CLOCK_MONOTONIC);

    if (block_size == 0 || block_size > BUFFER_SIZE) {
        return -1;
    }

    FILE *file = fopen(path, "rb");

    if (file == NULL) {
        perror("fopen (fread)");
        return -1;
    }

    unsigned char file_buf[BUFFER_SIZE];

    size_t pos = 0;
    int result = 0;

    for (;;) {

        size_t n = fread(
            file_buf,
            1,
            block_size,
            file
        );

        pos += n;

        if (n < block_size) {

            if (ferror(file) || !feof(file)) {
                result = -1;
            }

            break;
        }
    }

    if (pos != size) {
        result = -1;
    }

    if (fclose(file) == EOF) {
        perror("fclose (fread)");
        result = -1;
    }

    if (result == 0) {
        printf(
            " fread  block=%-4zu %9.3f ms OK\n",
            block_size,
            elapsed(CLOCK_MONOTONIC, start) * 1000
        );
    }

    return result;
}


/* =========================================
   STAGE2
   FPUTC
   ========================================= */

int test_fputc(
    const char *path,
    const unsigned char *data,
    size_t size
)
{
    double start = now(CLOCK_MONOTONIC);

    FILE *file = fopen(path, "wb");

    if (file == NULL) {
        perror("fopen (fputc)");
        return -1;
    }

    int result = 0;

    for (size_t i = 0; i < size; ++i) {

        if (fputc(data[i], file) == EOF) {
            result = -1;
            break;
        }
    }

    if (fclose(file) == EOF) {
        perror("fclose (fputc)");
        result = -1;
    }

    if (result == 0) {
        printf(
            " fputc               %9.3f ms OK\n",
            elapsed(CLOCK_MONOTONIC, start) * 1000
        );
    }

    return result;
}


/* =========================================
   STAGE2
   FGETC
   ========================================= */

int test_fgetc(
    const char *path,
    size_t size
)
{
    double start = now(CLOCK_MONOTONIC);

    FILE *file = fopen(path, "rb");

    if (file == NULL) {
        perror("fopen (fgetc)");
        return -1;
    }

    size_t pos = 0;
    int c;

    while ((c = fgetc(file)) != EOF) {
        pos++;
    }

    int result =
        (ferror(file) || pos != size) ? -1 : 0;

    if (fclose(file) == EOF) {
        perror("fclose (fgetc)");
        result = -1;
    }

    if (result == 0) {
        printf(
            " fgetc               %9.3f ms OK\n",
            elapsed(CLOCK_MONOTONIC, start) * 1000
        );
    }

    return result;
}


/* =========================================
   STAGE2
   FSCANF
   ========================================= */

int test_fscanf(
    const char *path,
    size_t size
)
{
    double start = now(CLOCK_MONOTONIC);

    FILE *file = fopen(path, "rb");

    if (file == NULL) {
        perror("fopen (fscanf)");
        return -1;
    }

    size_t pos = 0;
    char c;
    int scanned;

    while ((scanned = fscanf(file, "%c", &c)) == 1) {
        pos++;
    }

    int result =
        (scanned != EOF ||
         !feof(file) ||
         ferror(file) ||
         pos != size) ? -1 : 0;

    if (fclose(file) == EOF) {
        perror("fclose (fscanf)");
        result = -1;
    }

    if (result == 0) {
        printf(
            " fscanf              %9.3f ms OK\n",
            elapsed(CLOCK_MONOTONIC, start) * 1000
        );
    }

    return result;
}


/* =========================================
   STAGE3
   WAITING FOR TIMER EVENTS
   ========================================= */

enum wait_mode {
    WAIT_BUSY,
    WAIT_SLEEP,
    WAIT_POLL
};


int test_wait(enum wait_mode mode)
{
    const char *name;

    switch (mode) {

        case WAIT_BUSY:
            name = "busy";
            break;

        case WAIT_SLEEP:
            name = "sleep";
            break;

        case WAIT_POLL:
            name = "poll";
            break;

        default:
            return -1;
    }

    int fd = timerfd_create(
        CLOCK_MONOTONIC,
        TFD_NONBLOCK | TFD_CLOEXEC
    );

    if (fd == -1) {
        perror("timerfd_create");
        return -1;
    }

    struct itimerspec timer = {0};

    timer.it_interval.tv_sec =
        INTERVAL_NS / NS_PER_SEC;

    timer.it_interval.tv_nsec =
        INTERVAL_NS % NS_PER_SEC;

    if (clock_gettime(
            CLOCK_MONOTONIC,
            &timer.it_value
        ) == -1) {

        perror("clock_gettime");
        close(fd);
        return -1;
    }

    timer.it_value.tv_sec +=
        timer.it_interval.tv_sec;

    timer.it_value.tv_nsec +=
        timer.it_interval.tv_nsec;

    if (timer.it_value.tv_nsec >= NS_PER_SEC) {

        timer.it_value.tv_sec++;

        timer.it_value.tv_nsec -= NS_PER_SEC;
    }

    if (timerfd_settime(
            fd,
            TFD_TIMER_ABSTIME,
            &timer,
            NULL
        ) == -1) {

        perror("timerfd_settime");
        close(fd);
        return -1;
    }

    struct timer_stats stats = {0};

    stats.first_deadline =
        (double)timer.it_value.tv_sec +
        (double)timer.it_value.tv_nsec / NS_PER_SEC;

    double wall = now(CLOCK_MONOTONIC);

    double cpu = now(CLOCK_PROCESS_CPUTIME_ID);

    int result = 0;


    /* =====================================
       PETLA OCZEKIWANIA
       ===================================== */

    while (stats.count < EXPIRATION_COUNT) {

        /* WAIT_POLL */

        if (mode == WAIT_POLL) {

            struct pollfd pfd = {
                .fd = fd,
                .events = POLLIN
            };

            int ready = poll(&pfd, 1, -1);

            if (ready == -1) {

                if (errno == EINTR) {
                    continue;
                }

                perror("poll");
                result = -1;
                break;
            }

            if (pfd.revents &
                (POLLERR | POLLHUP | POLLNVAL)) {

                fprintf(
                    stderr,
                    "poll: zdarzenie bledu\n"
                );

                result = -1;
                break;
            }

            if ((pfd.revents & POLLIN) == 0) {
                continue;
            }
        }


        /* ODCZYT TIMERA */

        uint64_t expirations = 0;

        ssize_t n = read(
            fd,
            &expirations,
            sizeof(expirations)
        );


        /* UDANY ODCZYT */

        if (n == (ssize_t)sizeof(expirations)) {

            record_expirations(
                &stats,
                expirations,
                now(CLOCK_MONOTONIC)
            );

            continue;
        }


        /* PRZERWANIE SYGNALEM */

        if (n == -1 && errno == EINTR) {
            continue;
        }


        /* BRAK DOSTEPNEGO ZDARZENIA */

        if (n == -1 &&
            (errno == EAGAIN ||
             errno == EWOULDBLOCK)) {

            /* WAIT_SLEEP */

            if (mode == WAIT_SLEEP) {

                struct timespec remaining = {
                    .tv_sec = INTERVAL_NS / NS_PER_SEC,
                    .tv_nsec = INTERVAL_NS % NS_PER_SEC
                };

                while (nanosleep(
                           &remaining,
                           &remaining
                       ) == -1) {

                    if (errno != EINTR) {

                        perror("nanosleep");

                        result = -1;
                        break;
                    }
                }

                if (result != 0) {
                    break;
                }
            }

            /*
             * WAIT_BUSY:
             * Natychmiast ponawia read().
             *
             * WAIT_SLEEP:
             * Usypia proces i ponawia read().
             *
             * WAIT_POLL:
             * Wraca do oczekiwania przez poll().
             */

            continue;
        }


        /* INNY BLAD ODCZYTU */

        if (n == -1) {

            perror("read (timerfd)");

        } else {

            fprintf(
                stderr,
                "read (timerfd): niepelny odczyt\n"
            );
        }

        result = -1;
        break;
    }


    /* =====================================
       POMIAR CZASU
       ===================================== */

    double wall_ms =
        elapsed(CLOCK_MONOTONIC, wall) * 1000;

    double cpu_ms =
        elapsed(CLOCK_PROCESS_CPUTIME_ID, cpu) * 1000;


    /* ZAMKNIECIE TIMERA */

    if (close(fd) == -1) {

        perror("close (timerfd)");

        result = -1;
    }


    /* SPRAWDZENIE LICZBY ZDARZEN */

    if (stats.count != EXPIRATION_COUNT) {
        result = -1;
    }


    /* WYSWIETLENIE WYNIKOW */

    if (result == 0) {

        printf(
            " %-5s wall=%7.1f ms CPU=%7.1f ms "
            "expirations=%-2zu successful_reads=%-2zu "
            "avg delay=%6.2f ms max delay=%6.2f ms OK\n",

            name,
            wall_ms,
            cpu_ms,
            stats.count,
            stats.reads,
            stats.total_delay / stats.count * 1000,
            stats.max_delay * 1000
        );
    }

    return result;
}


/* =========================================
   MAIN
   ========================================= */

int main(void)
{
    /* PRZYGOTOWANIE DANYCH */

    static unsigned char data[DATA_SIZE];

    for (size_t i = 0; i < sizeof(data); ++i) {

        data[i] = (unsigned char)(
            i * 37 + i / 256
        );
    }


    /* KATALOG TYMCZASOWY */

    char directory[] =
        "/tmp/sop1-workshop-XXXXXX";

    if (mkdtemp(directory) == NULL) {

        perror("mkdtemp");

        return EXIT_FAILURE;
    }

    printf(
        "Temporary directory: %s\n",
        directory
    );

    if (chdir(directory) == -1) {

        perror("chdir");

        rmdir(directory);

        return EXIT_FAILURE;
    }


    int failed = 0;


    /* =====================================
       STAGE1
       POSIX WRITE AND READ
       ===================================== */

    puts("POSIX: WRITE AND READ");

    failed |= report_result(
        "write block=1",
        test_write(
            "write_1",
            data,
            sizeof(data),
            1
        )
    );

    failed |= report_result(
        "read block=1",
        test_read(
            "write_1",
            sizeof(data),
            1
        )
    );

    failed |= report_result(
        "write block=4096",
        test_write(
            "write_4096",
            data,
            sizeof(data),
            4096
        )
    );

    failed |= report_result(
        "read block=4096",
        test_read(
            "write_4096",
            sizeof(data),
            4096
        )
    );


    /* =====================================
       STAGE2
       FWRITE AND FREAD
       ===================================== */

    puts("C STREAMS: FWRITE AND FREAD");

    failed |= report_result(
        "fwrite block=1",
        test_fwrite(
            "fwrite_1",
            data,
            sizeof(data),
            1
        )
    );

    failed |= report_result(
        "fread block=1",
        test_fread(
            "fwrite_1",
            sizeof(data),
            1
        )
    );

    failed |= report_result(
        "fwrite block=4096",
        test_fwrite(
            "fwrite_4096",
            data,
            sizeof(data),
            4096
        )
    );

    failed |= report_result(
        "fread block=4096",
        test_fread(
            "fwrite_4096",
            sizeof(data),
            4096
        )
    );


    /* =====================================
       STAGE2
       CHARACTER AND FORMATTED I/O
       ===================================== */

    puts("C STREAMS: CHARACTER AND FORMATTED I/O");

    failed |= report_result(
        "fputc",
        test_fputc(
            "fputc_path",
            data,
            sizeof(data)
        )
    );

    failed |= report_result(
        "fgetc",
        test_fgetc(
            "fputc_path",
            sizeof(data)
        )
    );

    failed |= report_result(
        "fscanf",
        test_fscanf(
            "fputc_path",
            sizeof(data)
        )
    );


    /* =====================================
       STAGE3
       WAITING FOR EVENTS
       ===================================== */

    puts("WAITING FOR EVENTS");

    failed |= report_result(
        "busy",
        test_wait(WAIT_BUSY)
    );

    failed |= report_result(
        "sleep",
        test_wait(WAIT_SLEEP)
    );

    failed |= report_result(
        "poll",
        test_wait(WAIT_POLL)
    );


    /* =====================================
       USUWANIE PLIKOW
       ===================================== */

    if (remove_test_file("write_1") == -1) {
        failed = 1;
    }

    if (remove_test_file("write_4096") == -1) {
        failed = 1;
    }

    if (remove_test_file("fwrite_1") == -1) {
        failed = 1;
    }

    if (remove_test_file("fwrite_4096") == -1) {
        failed = 1;
    }

    if (remove_test_file("fputc_path") == -1) {
        failed = 1;
    }


    /* USUWANIE KATALOGU */

    if (chdir("/tmp") == -1) {

        perror("chdir /tmp");

        failed = 1;
    }

    if (rmdir(directory) == -1) {

        perror("rmdir");

        failed = 1;
    }


    /* ZAKONCZENIE PROGRAMU */

    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}