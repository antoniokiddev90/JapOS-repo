#ifndef SDL_endian_h_
#define SDL_endian_h_
#include "SDL_stdinc.h"
#include "begin_code.h"
#ifdef __cplusplus
extern "C" {
#endif
#define SDL_LIL_ENDIAN 1234
#define SDL_BIG_ENDIAN 4321
#ifndef SDL_BYTEORDER
#define SDL_BYTEORDER SDL_LIL_ENDIAN
#endif
SDL_FORCE_INLINE Uint16 SDL_Swap16(Uint16 x) {
    return (Uint16)((x << 8) | (x >> 8));
}
SDL_FORCE_INLINE Uint32 SDL_Swap32(Uint32 x) {
    return (x << 24) | ((x << 8) & 0x00ff0000u) | ((x >> 8) & 0x0000ff00u) |
           (x >> 24);
}
SDL_FORCE_INLINE Uint64 SDL_Swap64(Uint64 x) {
    Uint32 low = (Uint32)x;
    Uint32 high = (Uint32)(x >> 32);
    return ((Uint64)SDL_Swap32(low) << 32) | (Uint64)SDL_Swap32(high);
}
SDL_FORCE_INLINE float SDL_SwapFloat(float x) {
    union {
        float f;
        Uint32 u;
    } value;
    value.f = x;
    value.u = SDL_Swap32(value.u);
    return value.f;
}
#define SDL_SwapLE16(X) (X)
#define SDL_SwapLE32(X) (X)
#define SDL_SwapLE64(X) (X)
#define SDL_SwapFloatLE(X) (X)
#define SDL_SwapBE16(X) SDL_Swap16(X)
#define SDL_SwapBE32(X) SDL_Swap32(X)
#define SDL_SwapBE64(X) SDL_Swap64(X)
#define SDL_SwapFloatBE(X) SDL_SwapFloat(X)
#ifdef __cplusplus
}
#endif
#include "close_code.h"
#endif
