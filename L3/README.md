# SOP L3 — szablony C do laboratorium

Siedem **samodzielnych, edukacyjnych** programow w C (POSIX, Linux/WSL). Kazdy ma wlasna funkcje `main`, dlatego kompiluj je **osobno**.

| Plik | Temat | Uruchomienie |
| --- | --- | --- |
| `zadanie1_licznik.c` | pthread_create/join + mutex | `./zadanie1_licznik 5` |
| `zadanie2_sigint_stop.c` | SIGINT, sigwait, flaga STOP | `./zadanie2_sigint_stop 3` (Ctrl+C) |
| `zadanie3_cancel_cleanup.c` | pthread_cancel, cleanup_push/pop | `./zadanie3_cancel_cleanup 6` |
| `zadanie4_detached_galton.c` | pthread detached, licznik aktywnych | `./zadanie4_detached_galton 4 1000` |
| `zadanie5_tablica_mutexow.c` | tablica mutexow, deadlock | `./zadanie5_tablica_mutexow 8 4` |
| `zadanie6_sygnaly_tablica.c` | SIGUSR1/2, SIGALRM, SIGINT | `./zadanie6_sygnaly_tablica 8 3` |
| `zadanie7_bufor_cykliczny.c` | producent-konsument, dwa bufory, Ctrl+C | `./zadanie7_bufor_cykliczny` (Ctrl+C) |

## Kompilacja wszystkich

```bash
make
```

Lub pojedynczego programu:

```bash
gcc -std=c11 -Wall -Wextra -Wpedantic -pthread zadanie1_licznik.c -o zadanie1_licznik
./zadanie1_licznik 5
```

Usuniecie skompilowanych programow:

```bash
make clean
```

## Testowanie sygnalow

Dla zadania 6 w drugim terminalu uzyj PID wypisanego przez program:

```bash
kill -USR1 PID   # wypisz tablice
kill -USR2 PID   # przetasuj
kill -INT  PID   # bezpiecznie zakoncz
```

Dla programow 2 i 7 uzyj Ctrl+C.

## Wazne uwagi

- To **szablony treningowe**, nie gotowe rozwiazania nieznanego zadania egzaminacyjnego. Trzeba dopasowac wymagania do polecenia.
- Zadanie 7 **symuluje** odtwarzacz wideo; nie korzysta z zewnetrznego `video-player.h`.
- W watkach `detached` nie wykonuje sie `pthread_join`; pokazano czekanie za pomoca licznika `active`.
- Sygnaly sa maskowane przed utworzeniem watkow i odbierane przez `sigwait`.
- W zadaniu 5 i 6 kilka mutexow blokuje sie konsekwentnie w kolejnosci rosnacych indeksow.
- Kod jest przeznaczony na Linux / WSL (POSIX Threads), nie na natywne MSVC / Windows.
