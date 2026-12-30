#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_frames(int argc, char **argv, int *fullscreen) {
    int frames = 0;
    *fullscreen = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--fullscreen") == 0) *fullscreen = 1;
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            frames = atoi(argv[++i]);
        else if (strncmp(argv[i], "--frames=", 9) == 0)
            frames = atoi(argv[i] + 9);
    }
    return frames;
}

int main(int argc, char **argv) {
    int fullscreen = 0;
    int frame_limit = parse_frames(argc, argv, &fullscreen);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "sdldemo: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Log("sdldemo: video driver %s", SDL_GetCurrentVideoDriver());
    Uint32 window_flags = SDL_WINDOW_SHOWN;
    if (fullscreen) window_flags |= SDL_WINDOW_FULLSCREEN;
    SDL_Window *window = SDL_CreateWindow(
        "SDL2 on JapOS", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640, 480,
        window_flags);
    if (!window) {
        fprintf(stderr, "sdldemo: SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window, &width, &height);
    SDL_Renderer *renderer =
        SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) {
        fprintf(stderr, "sdldemo: SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_RendererInfo info;
    if (SDL_GetRendererInfo(renderer, &info) == 0)
        SDL_Log("sdldemo: renderer %s", info.name);
    SDL_Texture *texture = SDL_CreateTexture(
        renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 128, 128);
    if (!texture) {
        fprintf(stderr, "sdldemo: SDL_CreateTexture failed: %s\n", SDL_GetError());
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    Uint32 *pixels = (Uint32 *)malloc(128 * 128 * sizeof(Uint32));
    if (!pixels) {
        SDL_DestroyTexture(texture);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_PixelFormat *format = SDL_AllocFormat(SDL_PIXELFORMAT_ARGB8888);
    for (int y = 0; y < 128; y++) {
        for (int x = 0; x < 128; x++) {
            int checker = ((x / 16) + (y / 16)) % 2;
            Uint8 r = checker ? 255 : (Uint8)(x * 2);
            Uint8 g = checker ? 180 : (Uint8)(y * 2);
            Uint8 b = checker ? 40 : 220;
            pixels[y * 128 + x] = SDL_MapRGBA(format, r, g, b, 255);
        }
    }
    SDL_FreeFormat(format);
    SDL_UpdateTexture(texture, NULL, pixels, 128 * 4);
    free(pixels);
    int player_x = width / 2 - 24;
    int player_y = height / 2 - 24;
    int player_size = 48;
    int mouse_x = width / 2;
    int mouse_y = height / 2;
    int paused = 0;
    int running = 1;
    int frames = 0;
    Uint64 start = SDL_GetPerformanceCounter();
    Uint64 last_title = start;
    int title_frames = 0;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running = 0;
            else if (event.type == SDL_KEYDOWN) {
                SDL_Keycode key = event.key.keysym.sym;
                if (key == SDLK_ESCAPE || key == SDLK_q) running = 0;
                else if (key == SDLK_SPACE) paused = !paused;
                else if (key == SDLK_LEFT) player_x -= 16;
                else if (key == SDLK_RIGHT) player_x += 16;
                else if (key == SDLK_UP) player_y -= 16;
                else if (key == SDLK_DOWN) player_y += 16;
            } else if (event.type == SDL_MOUSEMOTION) {
                mouse_x = event.motion.x;
                mouse_y = event.motion.y;
            } else if (event.type == SDL_MOUSEBUTTONDOWN) {
                player_x = event.button.x - player_size / 2;
                player_y = event.button.y - player_size / 2;
            } else if (event.type == SDL_MOUSEWHEEL) {
                player_size += event.wheel.y * 4;
                if (player_size < 16) player_size = 16;
                if (player_size > 160) player_size = 160;
            } else if (event.type == SDL_WINDOWEVENT &&
                       event.window.event == SDL_WINDOWEVENT_CLOSE) {
                running = 0;
            }
        }
        if (player_x < 0) player_x = 0;
        if (player_y < 0) player_y = 0;
        if (player_x > width - player_size) player_x = width - player_size;
        if (player_y > height - player_size) player_y = height - player_size;
        Uint32 ticks = SDL_GetTicks();
        int phase = paused ? 0 : (int)(ticks / 8);
        SDL_SetRenderDrawColor(renderer, 18, 24, 48, 255);
        SDL_RenderClear(renderer);
        for (int i = 0; i < 12; i++) {
            SDL_Rect bar;
            bar.x = (i * 67 + phase) % (width + 80) - 40;
            bar.y = 30 + i * ((height - 80) / 12);
            bar.w = 90;
            bar.h = 14;
            SDL_SetRenderDrawColor(renderer, (Uint8)(60 + i * 14),
                                   (Uint8)(200 - i * 10), 255, 255);
            SDL_RenderFillRect(renderer, &bar);
        }
        SDL_Rect texture_rect;
        texture_rect.x = width / 2 - 96;
        texture_rect.y = height / 2 - 96;
        texture_rect.w = 192;
        texture_rect.h = 192;
        SDL_RenderCopy(renderer, texture, NULL, &texture_rect);
        SDL_Rect player;
        player.x = player_x;
        player.y = player_y;
        player.w = player_size;
        player.h = player_size;
        SDL_SetRenderDrawColor(renderer, 255, 220, 60, 255);
        SDL_RenderFillRect(renderer, &player);
        SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
        SDL_RenderDrawRect(renderer, &player);
        SDL_RenderDrawLine(renderer, mouse_x - 12, mouse_y, mouse_x + 12, mouse_y);
        SDL_RenderDrawLine(renderer, mouse_x, mouse_y - 12, mouse_x, mouse_y + 12);
        for (int i = 0; i < 5; i++)
            SDL_RenderDrawPoint(renderer, 20 + i * 8, 20);
        SDL_RenderPresent(renderer);
        frames++;
        title_frames++;
        Uint64 now = SDL_GetPerformanceCounter();
        Uint64 frequency = SDL_GetPerformanceFrequency();
        if (now - last_title >= frequency / 2 && frequency > 0) {
            double fps = (double)title_frames * (double)frequency /
                         (double)(now - last_title);
            char title[128];
            SDL_snprintf(title, sizeof(title), "SDL2 on JapOS - %.1f fps", fps);
            SDL_SetWindowTitle(window, title);
            last_title = now;
            title_frames = 0;
        }
        if (frame_limit > 0 && frames >= frame_limit) running = 0;
        if (!frame_limit) SDL_Delay(1);
    }
    Uint64 end = SDL_GetPerformanceCounter();
    Uint64 frequency = SDL_GetPerformanceFrequency();
    double seconds = frequency ? (double)(end - start) / (double)frequency : 0.0;
    double fps = seconds > 0.0 ? (double)frames / seconds : 0.0;
    printf("sdldemo: driver=%s window=%dx%d frames=%d fps=%.1f\n",
           SDL_GetCurrentVideoDriver(), width, height, frames, fps);
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
