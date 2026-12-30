#ifndef JAPOS_BROWSER_GLUE_TIME_H
#define JAPOS_BROWSER_GLUE_TIME_H
#include <sys/types.h>
#include <stddef.h>
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCKS_PER_SEC 1000000
struct timespec {
    time_t tv_sec;
    long tv_nsec;
};
struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
    long tm_gmtoff;
    const char *tm_zone;
};
int clock_gettime(int clock_id, struct timespec *ts);
time_t time(time_t *timer);
clock_t clock(void);
double difftime(time_t end, time_t start);
int nanosleep(const struct timespec *request, struct timespec *remain);
struct tm *gmtime(const time_t *timer);
struct tm *gmtime_r(const time_t *timer, struct tm *result);
struct tm *localtime(const time_t *timer);
struct tm *localtime_r(const time_t *timer, struct tm *result);
time_t mktime(struct tm *tm);
size_t strftime(char *buf, size_t size, const char *fmt, const struct tm *tm);
char *ctime(const time_t *timer);
char *ctime_r(const time_t *timer, char *buf);
char *asctime(const struct tm *tm);
char *asctime_r(const struct tm *tm, char *buf);
struct tm *japos_browser_gmtime_r(const time_t *timer, struct tm *result);
struct tm *japos_browser_localtime_r(const time_t *timer, struct tm *result);
#define gmtime_r japos_browser_gmtime_r
#define localtime_r japos_browser_localtime_r
#endif
