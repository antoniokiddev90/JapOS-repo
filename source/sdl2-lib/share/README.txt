SDL2 2.32.10 minimal port for JapOS

This package installs lib/libSDL2.a, the SDL2 headers under
share/include/SDL2 and the sdldemo program. SDL is copyright Sam
Lantinga and contributors and is used under the zlib license; see
licenses/SDL.txt in the package. The JapOS video and timer glue and
sdldemo are MIT; see licenses/MIT.txt.

Compile a program for JapOS with the package build.sh pattern on
the host. The native cc command would be:

    cc -I/usr/share/sdl2-lib/include app.c -lSDL2 -lgui -o app

but in the QEMU test environment cc -c on a program including
<SDL2/SDL.h> did not finish within 180 seconds, so native
compilation is a documented limit for now.

Include <SDL.h> or <SDL2/SDL.h>. The -lgui part is required because
the JapOS video driver talks to the window manager through libgui
when a desktop is running.

Supported in this minimal port:

- SDL_Init/SDL_Quit with video, events and timer subsystems.
- One video driver, "japos": SDL_CreateWindow opens a libgui window
  when the window manager is running, otherwise a direct fullscreen
  surface through /dev/gpu0 VirtioGPU with framebuffer fallback.
  SDL_WINDOW_FULLSCREEN always takes the direct path. Windowed
  windows are clamped to the libgui limits of 960x660.
- Software renderer: SDL_CreateRenderer with SDL_RENDERER_SOFTWARE
  or 0, SDL_RenderClear, points, lines, rectangles, filled
  rectangles, SDL_RenderCopy and SDL_RenderCopyEx from textures,
  SDL_RenderPresent through damage rectangles and page flip.
- Surfaces and pixels: SDL_CreateRGBSurface and
  SDL_CreateRGBSurfaceWithFormat, SDL_BlitSurface, SDL_FillRect,
  SDL_MapRGB/SDL_MapRGBA and the upstream pixel format conversion.
- Textures: SDL_CreateTexture, SDL_UpdateTexture, locking and
  render targets through the upstream software renderer.
- Events: SDL_PollEvent, SDL_WaitEvent and SDL_WaitEventTimeout with
  keyboard, text input, mouse motion, buttons, wheel, window close
  and focus, and SDL_QUIT. The window manager reports key presses
  only, so key-up events are synthesized by SDL autorelease there;
  the direct path also reports presses from the console keyboard.
- Timer: SDL_GetTicks, SDL_GetTicks64, SDL_Delay,
  SDL_GetPerformanceCounter and SDL_GetPerformanceFrequency from
  the monotonic clock.
- SDL_GetError, SDL_Log, hints, clipboard text held in memory,
  SDL_RWops file access and the upstream SDL standard library.

Not supported, with clear errors or dummy drivers:

- Audio opens through the upstream dummy driver and produces no
  sound. Joystick, game controller, haptic, sensor and HIDAPI are
  disabled. Threads are disabled because JapOS has no pthread yet;
  SDL_CreateThread and SDL_AddTimer callbacks fail with clear errors. OpenGL, Vulkan and Metal windows fail in
  SDL_CreateWindow with an explanatory error. SDL_CreateRenderer
  with SDL_RENDERER_ACCELERATED or SDL_RENDERER_PRESENTVSYNC fails
  because only the software renderer exists. Shared library loading
  is disabled. Filesystem base and preference paths use the dummy
  driver. There is no visible hardware cursor in direct fullscreen
  mode, although mouse events still arrive.

Run the demo from the desktop or a shell:

    sdldemo
    sdldemo --frames 120
    sdldemo --fullscreen --frames 120

Arrows move the square, space pauses, mouse click moves it, the
wheel resizes it, and q or Escape quits.
