#include "SDL_internal.h"
#include "SDL_timer.h"
#include <time.h>
#include <errno.h>

static Uint64 start_ns;
static int ticks_started;

static Uint64 now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (Uint64)ts.tv_sec * 1000000000ULL + (Uint64)ts.tv_nsec;
}

void SDL_TicksInit(void) {
    if (ticks_started) return;
    start_ns = now_ns();
    ticks_started = 1;
}

void SDL_TicksQuit(void) {
    ticks_started = 0;
    start_ns = 0;
}

Uint64 SDL_GetTicks64(void) {
    if (!ticks_started) SDL_TicksInit();
    Uint64 now = now_ns();
    if (now < start_ns) return 0;
    return (now - start_ns) / 1000000ULL;
}

Uint64 SDL_GetPerformanceCounter(void) {
    if (!ticks_started) SDL_TicksInit();
    Uint64 now = now_ns();
    if (now < start_ns) return 0;
    return now - start_ns;
}

Uint64 SDL_GetPerformanceFrequency(void) {
    return 1000000000ULL;
}

void SDL_Delay(Uint32 ms) {
    struct timespec request;
    request.tv_sec = (long)(ms / 1000);
    request.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&request, &request) != 0 && errno == EINTR) {
    }
}

Uint32 SDL_GetTicks(void) {
    return (Uint32)SDL_GetTicks64();
}

int SDL_TimerInit(void) {
    SDL_TicksInit();
    return 0;
}

void SDL_TimerQuit(void) {
}

SDL_TimerID SDL_AddTimer(Uint32 interval, SDL_TimerCallback callback, void *param) {
    (void)interval;
    (void)callback;
    (void)param;
    SDL_SetError("JapOS SDL: timer callbacks need threads, which are not supported yet");
    return 0;
}

SDL_bool SDL_RemoveTimer(SDL_TimerID id) {
    (void)id;
    return SDL_FALSE;
}
