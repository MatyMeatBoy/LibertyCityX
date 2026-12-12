#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* PC diagnostic for a fresh profile. Offsets are from the first swap.
 * Menu and cutscene input uses the normal SDL2 event path. */
struct RouteEvent {
    Uint32 ms;
    SDL_Keycode key;
    Uint32 type;
};

static const struct RouteEvent intro[] = {
    {2000, SDLK_RETURN, SDL_KEYDOWN}, {2100, SDLK_RETURN, SDL_KEYUP},
    {3000, SDLK_RETURN, SDL_KEYDOWN}, {3100, SDLK_RETURN, SDL_KEYUP},
    {4200, SDLK_DOWN, SDL_KEYDOWN}, {4300, SDLK_DOWN, SDL_KEYUP},
    {5100, SDLK_RETURN, SDL_KEYDOWN}, {5200, SDLK_RETURN, SDL_KEYUP},
    {8800, SDLK_RETURN, SDL_KEYDOWN}, {8900, SDLK_RETURN, SDL_KEYUP},
    {10300, SDLK_RETURN, SDL_KEYDOWN}, {10400, SDLK_RETURN, SDL_KEYUP},
    {12200, SDLK_RETURN, SDL_KEYDOWN}, {12300, SDLK_RETURN, SDL_KEYUP},
};
static const struct RouteEvent walk[] = {
    {18000, SDLK_w, SDL_KEYDOWN}, {21500, SDLK_w, SDL_KEYUP},
    {22000, SDLK_d, SDL_KEYDOWN}, {23500, SDLK_d, SDL_KEYUP},
    {26500, 0, SDL_QUIT},
};
static const struct RouteEvent drive[] = {
    {17800, SDLK_RETURN, SDL_KEYDOWN}, {17950, SDLK_RETURN, SDL_KEYUP},
    {22000, SDLK_w, SDL_KEYDOWN},
    {23400, SDLK_d, SDL_KEYDOWN}, {24600, SDLK_d, SDL_KEYUP},
    {26900, SDLK_w, SDL_KEYUP},
    {27000, SDLK_s, SDL_KEYDOWN}, {28000, SDLK_s, SDL_KEYUP},
    {30000, 0, SDL_QUIT},
};

static Uint32 play_delay_ms(void)
{
    const char *value = getenv("RE3_PORTLAND_PLAY_DELAY_MS");
    if (!value)
        return 0;

    char *end;
    const unsigned long delay = strtoul(value, &end, 10);
    if (end == value || *end || delay > 20000) {
        fputs("portland_start: expected RE3_PORTLAND_PLAY_DELAY_MS in 0..20000\n", stderr);
        abort();
    }
    return (Uint32)delay;
}

static void capture(SDL_Window *window, const char *path)
{
    enum { PACK_ALIGNMENT = 0x0d05, RGBA = 0x1908, UNSIGNED_BYTE = 0x1401 };
    void (*read_pixels)(int, int, int, int, unsigned, unsigned, void *) =
        (__typeof__(read_pixels))SDL_GL_GetProcAddress("glReadPixels");
    void (*get_integer)(unsigned, int *) =
        (__typeof__(get_integer))SDL_GL_GetProcAddress("glGetIntegerv");
    void (*pixel_store)(unsigned, int) =
        (__typeof__(pixel_store))SDL_GL_GetProcAddress("glPixelStorei");
    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(window, &w, &h);
    if (!read_pixels || !get_integer || !pixel_store || w < 1 || h < 1 || w > 4096 || h > 4096) {
        fputs("portland_start: no supported drawable for capture\n", stderr);
        return;
    }

    unsigned char *rgba = calloc((size_t)w * (size_t)h, 4);
    if (!rgba) {
        perror("portland_start: calloc");
        return;
    }
    FILE *out = fopen(path, "wx");
    if (!out) {
        perror("portland_start: capture");
        free(rgba);
        return;
    }

    int pack = 4;
    get_integer(PACK_ALIGNMENT, &pack);
    pixel_store(PACK_ALIGNMENT, 1);
    read_pixels(0, 0, w, h, RGBA, UNSIGNED_BYTE, rgba);
    pixel_store(PACK_ALIGNMENT, pack);
    const int step_x = (w + 319) / 320;
    const int step_y = (h + 239) / 240;
    fprintf(out, "P6\n%d %d\n255\n", (w + step_x - 1) / step_x, (h + step_y - 1) / step_y);
    unsigned char row[320 * 3];
    for (int y = h - 1; y >= 0; y -= step_y) {
        size_t bytes = 0;
        for (int x = 0; x < w; x += step_x) {
            const unsigned char *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
            row[bytes++] = p[0];
            row[bytes++] = p[1];
            row[bytes++] = p[2];
        }
        fwrite(row, 1, bytes, out);
    }
    free(rgba);
    if (fclose(out) != 0)
        perror("portland_start: write capture");
}

void SDL_GL_SwapWindow(SDL_Window *window)
{
    static void (*swap)(SDL_Window *);
    static size_t index;
    static Uint32 start;
    static Uint32 play_delay;
    static const struct RouteEvent *play;
    static size_t count;
    static const char *capture_path;
    if (!swap) {
        swap = (void (*)(SDL_Window *))dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
        if (!swap)
            abort();
        start = SDL_GetTicks();
        play_delay = play_delay_ms();
        play = getenv("RE3_PORTLAND_DRIVE") ? drive : walk;
        count = SDL_arraysize(intro) + (play == drive ? SDL_arraysize(drive) : SDL_arraysize(walk));
        capture_path = getenv("RE3_CAPTURE_PATH");
    }
    if (capture_path && *capture_path && SDL_GetTicks() - start >= 24000 + play_delay) {
        capture(window, capture_path);
        capture_path = NULL;
    }
    swap(window);
    if (index == count)
        return;
    const int in_intro = index < SDL_arraysize(intro);
    const struct RouteEvent *next = in_intro
        ? &intro[index] : &play[index - SDL_arraysize(intro)];
    if (SDL_GetTicks() - start < next->ms + (in_intro ? 0 : play_delay))
        return;

    const Uint32 type = next->type;
    SDL_Event event = {.type = type};
    if (type != SDL_QUIT) {
        event.key.state = type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED;
        event.key.keysym.sym = next->key;
        event.key.keysym.scancode = SDL_GetScancodeFromKey(next->key);
    }
    if (SDL_PushEvent(&event) != 1) {
        fprintf(stderr, "portland_start: SDL event %zu failed\n", index);
        abort();
    }

    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        const uint64_t when = (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
        fprintf(stderr, "# route_event=%zu target_ms=%" PRIu32 " monotonic_ns=%" PRIu64 "\n",
                index, next->ms, when);
    }
    ++index;
}
