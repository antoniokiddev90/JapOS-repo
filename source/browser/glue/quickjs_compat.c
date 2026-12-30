#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#include <fenv.h>
#undef gmtime_r
#undef localtime_r

struct tm *japos_browser_gmtime_r(const time_t *timer, struct tm *result)
{
    struct tm *res = gmtime_r(timer, result);
    if (res) {
        result->tm_gmtoff = 0;
        result->tm_zone = "UTC";
    }
    return res;
}

struct tm *japos_browser_localtime_r(const time_t *timer, struct tm *result)
{
    struct tm *res = localtime_r(timer, result);
    if (res) {
        result->tm_gmtoff = 0;
        result->tm_zone = "UTC";
    }
    return res;
}

long lrint(double x)
{
    long res;
    __asm__ volatile("cvtsd2si %1, %0" : "=r"(res) : "x"(x));
    return res;
}

long long llrint(double x)
{
    long long res;
    __asm__ volatile("cvtsd2si %1, %0" : "=r"(res) : "x"(x));
    return res;
}

int pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr)
{
    (void)attr;
    mutex->state = 0;
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex)
{
    (void)mutex;
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    (void)mutex;
    return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    (void)mutex;
    return 0;
}

int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr)
{
    (void)attr;
    cond->state = 0;
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond)
{
    (void)cond;
    return 0;
}

int pthread_cond_signal(pthread_cond_t *cond)
{
    (void)cond;
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond)
{
    (void)cond;
    return 0;
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
    struct timespec request;
    (void)cond;
    (void)mutex;
    request.tv_sec = 3600;
    request.tv_nsec = 0;
    for (;;)
        nanosleep(&request, NULL);
}

int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           const struct timespec *abstime)
{
    struct timespec now;
    struct timespec request;
    (void)cond;
    (void)mutex;
    clock_gettime(CLOCK_REALTIME, &now);
    request.tv_sec = abstime->tv_sec - now.tv_sec;
    request.tv_nsec = abstime->tv_nsec - now.tv_nsec;
    if (request.tv_nsec < 0) {
        request.tv_nsec += 1000000000L;
        request.tv_sec--;
    }
    if (request.tv_sec >= 0 && (request.tv_sec > 0 || request.tv_nsec > 0))
        nanosleep(&request, NULL);
    return ETIMEDOUT;
}

int fegetround(void)
{
    unsigned int mxcsr;
    __asm__ volatile("stmxcsr %0" : "=m"(mxcsr));
    return (int)(mxcsr & 0x6000u) >> 3;
}

int fesetround(int rounding_mode)
{
    unsigned int mxcsr;
    if (rounding_mode != FE_TONEAREST && rounding_mode != FE_DOWNWARD &&
        rounding_mode != FE_UPWARD && rounding_mode != FE_TOWARDZERO)
        return -1;
    __asm__ volatile("stmxcsr %0" : "=m"(mxcsr));
    mxcsr = (mxcsr & ~0x6000u) | ((unsigned int)rounding_mode << 3);
    __asm__ volatile("ldmxcsr %0" : : "m"(mxcsr));
    return 0;
}
