#include "core/log.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

static pthread_mutex_t g_log_mu = PTHREAD_MUTEX_INITIALIZER;

static void log_emit(const char *level, const char *component, const char *fmt, va_list ap) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm_utc;
    gmtime_r(&ts.tv_sec, &tm_utc);
    char tbuf[32];
    snprintf(tbuf, sizeof(tbuf), "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
             tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
             tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec, ts.tv_nsec / 1000000L);

    pthread_mutex_lock(&g_log_mu);
    fprintf(stderr, "%s [%s] [%s] ", tbuf, level, component);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    fflush(stderr);
    pthread_mutex_unlock(&g_log_mu);
}

void log_info(const char *component, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit("INFO", component, fmt, ap);
    va_end(ap);
}

void log_error(const char *component, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit("ERROR", component, fmt, ap);
    va_end(ap);
}
