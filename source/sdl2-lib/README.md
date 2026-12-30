# sdl2-lib package source

SDL 2.32.10 minimal port for JapOS, packaged as `sdl2-lib`.

Version choice: 2.32.10 is the last release of the real SDL2 line
before SDL2 entered maintenance mode and SDL3 took over, so JapOS
pins it as the fixed SDL2 version instead of tracking a moving
branch. The official archive `SDL2-2.32.10.tar.gz` came from
https://www.libsdl.org/release/SDL2-2.32.10.tar.gz with SHA-256
`5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165`.

License: SDL is under the zlib license, copyright Sam Lantinga and
contributors. The complete text is in `licenses/SDL.txt` and in
`upstream/LICENSE.txt`. The JapOS glue and demo are MIT, see
`licenses/MIT.txt`.

Layout:

- `upstream/include` and `upstream/src` are the unmodified SDL
  2.32.10 files for the minimal configuration: core, atomic, audio
  with the dummy driver, cpuinfo, events, file, haptic/joystick/
  sensor/loadso stubs, power, filesystem and locale dummies, misc,
  the software renderer, stdlib, libm, generic thread stubs, timer
  core and the video core with yuv2rgb. Platform drivers for other
  operating systems, the test suite and the build systems are not
  carried. No upstream file is modified.
- `glue/include/SDL_config.h` is the JapOS platform configuration.
  It is placed before the upstream include directory at build time
  and installed as `SDL2/SDL_config.h`, so the upstream
  `SDL_config.h` dispatcher is never used on JapOS.
- `glue/japos_video.c` is the JapOS video driver. It registers
  through the bootstrap slot the upstream video core reserves for
  the dummy driver, which is how a new platform plugs in without
  editing `SDL_video.c`; the driver reports its name as `japos`.
  Windowed windows go through libgui IPC, fullscreen or no window
  manager goes direct through `/dev/gpu0` VirtioGPU page flips with
  `/dev/fb0` framebuffer fallback. The window framebuffer surface
  is ARGB8888 and the upstream software renderer draws into it;
  present sends only damage rectangles.
- `glue/japos_timer.c` implements ticks, performance counter and
  delay from the JapOS monotonic clock and nanosleep.
- `sdldemo.c` is a demo using only the public SDL2 API.
- `build.sh` rebuilds `libSDL2.a` and `sdldemo` into the package
  staging tree. The dynapi is disabled at build time with
  `DYNAPI_NEEDS_DLOPEN` because JapOS has no dlopen, which is the
  upstream-supported switch for static platforms.

The support matrix is in `share/README.txt` and in `docs/sdl2.md`
in the JapOS tree.
