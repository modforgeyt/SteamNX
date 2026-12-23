/* A short step log for finding where a crash happened: each line is written
 * and the file closed at once, so it's on the SD card even if the app dies
 * right after. Only fixed text and numbers go in: never a token, password,
 * account name or code. The last run's log is kept as log-previous.txt. */
#ifndef STEAMNX_STEPLOG_H
#define STEAMNX_STEPLOG_H

void steplog_start(const char *folder); /* the folder must exist */
void steplog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Logs a line only the first time this flag is seen, for steps that repeat. */
#define steplog_once(...) do { static int once_; if (!__atomic_exchange_n(&once_, 1, __ATOMIC_RELAXED)) steplog(__VA_ARGS__); } while (0)

#endif
