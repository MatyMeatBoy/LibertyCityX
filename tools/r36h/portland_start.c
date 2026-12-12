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

void SDL_GL_SwapWindow(SDL_Window *window)
{
    static void (*swap)(SDL_Window *);
    static size_t index;
    static Uint32 start;
    static const struct RouteEvent *play;
    static size_t count;
    if (!swap) {
        swap = (void (*)(SDL_Window *))dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
        if (!swap)
            abort();
        start = SDL_GetTicks();
        play = getenv("RE3_PORTLAND_DRIVE") ? drive : walk;
        count = SDL_arraysize(intro) + (play == drive ? SDL_arraysize(drive) : SDL_arraysize(walk));
    }
    swap(window);
    if (index == count)
        return;
    const struct RouteEvent *next = index < SDL_arraysize(intro)
        ? &intro[index] : &play[index - SDL_arraysize(intro)];
    if (SDL_GetTicks() - start < next->ms)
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
