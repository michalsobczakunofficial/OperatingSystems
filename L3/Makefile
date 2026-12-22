CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic -pthread

PROGRAMS = zadanie1_licznik zadanie2_sigint_stop zadanie3_cancel_cleanup zadanie4_detached_galton zadanie5_tablica_mutexow zadanie6_sygnaly_tablica zadanie7_bufor_cykliczny

all: $(PROGRAMS)

%: %.c
	$(CC) $(CFLAGS) $< -o $@

clean:
	rm -f $(PROGRAMS)

.PHONY: all clean
