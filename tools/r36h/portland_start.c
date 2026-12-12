#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* PC diagnostic for a fresh profile. Offsets are from the first swap.
 * Menu and cutscene input uses the normal SDL2 event path. */
static const struct {
    Uint32 ms;
    SDL_Keycode key;
    Uint32 type;
} route[] = {
    {2000, SDLK_RETURN, SDL_KEYDOWN}, {2100, SDLK_RETURN, SDL_KEYUP},
    {3000, SDLK_RETURN, SDL_KEYDOWN}, {3100, SDLK_RETURN, SDL_KEYUP},
    {4200, SDLK_DOWN, SDL_KEYDOWN}, {4300, SDLK_DOWN, SDL_KEYUP},
    {5100, SDLK_RETURN, SDL_KEYDOWN}, {5200, SDLK_RETURN, SDL_KEYUP},
    {8800, SDLK_RETURN, SDL_KEYDOWN}, {8900, SDLK_RETURN, SDL_KEYUP},
    {10300, SDLK_RETURN, SDL_KEYDOWN}, {10400, SDLK_RETURN, SDL_KEYUP},
    {12200, SDLK_RETURN, SDL_KEYDOWN}, {12300, SDLK_RETURN, SDL_KEYUP},
    {18000, SDLK_w, SDL_KEYDOWN}, {21500, SDLK_w, SDL_KEYUP},
    {22000, SDLK_d, SDL_KEYDOWN}, {23500, SDLK_d, SDL_KEYUP},
    {26500, 0, SDL_QUIT},
};

void SDL_GL_SwapWindow(SDL_Window *window)
{
    static void (*swap)(SDL_Window *);
    static size_t index;
    static Uint32 start;
    if (!swap) {
        swap = (void (*)(SDL_Window *))dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
        if (!swap)
            abort();
        start = SDL_GetTicks();
    }
    swap(window);
    if (index == SDL_arraysize(route) || SDL_GetTicks() - start < route[index].ms)
        return;

    const Uint32 type = route[index].type;
    SDL_Event event = {.type = type};
    if (type != SDL_QUIT) {
        event.key.state = type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED;
        event.key.keysym.sym = route[index].key;
        event.key.keysym.scancode = SDL_GetScancodeFromKey(route[index].key);
    }
    if (SDL_PushEvent(&event) != 1) {
        fprintf(stderr, "portland_start: SDL event %zu failed\n", index);
        abort();
    }

    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        const uint64_t when = (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
        fprintf(stderr, "# route_event=%zu target_ms=%" PRIu32 " monotonic_ns=%" PRIu64 "\n",
                index, route[index].ms, when);
    }
    ++index;
}
