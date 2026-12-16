#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* SDL2 diagnostic for a fresh profile. The route starts at the first GL swap
 * or when the engine has entered the frontend on the Vulkan route. */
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
/* The Callahan Bridge approach runs straight with a slight bend to the
 * left. Earlier routes steered right for 1.2 s and rolled the Kuruma into
 * the barrier, which skewed the measured scene. */
static const struct RouteEvent drive[] = {
    {17800, SDLK_RETURN, SDL_KEYDOWN}, {17950, SDLK_RETURN, SDL_KEYUP},
    {22000, SDLK_w, SDL_KEYDOWN},
    {23600, SDLK_a, SDL_KEYDOWN}, {23720, SDLK_a, SDL_KEYUP},
    {28400, SDLK_w, SDL_KEYUP},
    {28500, SDLK_s, SDL_KEYDOWN}, {29500, SDLK_s, SDL_KEYUP},
    {30000, 0, SDL_QUIT},
};
#define TAP_AT(ms, key) {ms, key, SDL_KEYDOWN}, {(ms) + 90, key, SDL_KEYUP}
static const struct RouteEvent combat[] = {
    /* Grant weapons through the game's input path, then cycle past the bat. */
    TAP_AT(18000, SDLK_g), TAP_AT(18180, SDLK_u), TAP_AT(18360, SDLK_n), TAP_AT(18540, SDLK_s),
    TAP_AT(18720, SDLK_g), TAP_AT(18900, SDLK_u), TAP_AT(19080, SDLK_n), TAP_AT(19260, SDLK_s),
    TAP_AT(19440, SDLK_g), TAP_AT(19620, SDLK_u), TAP_AT(19800, SDLK_n), TAP_AT(19980, SDLK_s),
    TAP_AT(21000, SDLK_KP_ENTER), TAP_AT(21500, SDLK_KP_ENTER),
    {22500, SDLK_LCTRL, SDL_KEYDOWN}, {24500, SDLK_LCTRL, SDL_KEYUP},
    /* Exercise vehicle explosions through the stock cheat in the test profile. */
    TAP_AT(25500, SDLK_b), TAP_AT(25680, SDLK_a), TAP_AT(25860, SDLK_n), TAP_AT(26040, SDLK_g),
    TAP_AT(26220, SDLK_b), TAP_AT(26400, SDLK_a), TAP_AT(26580, SDLK_n), TAP_AT(26760, SDLK_g),
    TAP_AT(26940, SDLK_b), TAP_AT(27120, SDLK_a), TAP_AT(27300, SDLK_n), TAP_AT(27480, SDLK_g),
    {32500, 0, SDL_QUIT},
};
#undef TAP_AT
static const struct {
    const char *name;
    const char *keys;
} weather_inputs[] = {
    {"sunny", "skincancerforme"},
    {"cloudy", "ilikescotland"},
    {"rainy", "ilovescotland"},
    {"foggy", "peasoup"},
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

int SDL_SetWindowDisplayMode(SDL_Window *window, const SDL_DisplayMode *mode)
{
    static int (*set_mode)(SDL_Window *, const SDL_DisplayMode *);
    if (!set_mode) {
        set_mode = (__typeof__(set_mode))dlsym(RTLD_NEXT, "SDL_SetWindowDisplayMode");
        if (!set_mode)
            abort();
    }
    if (!getenv("RE3_R36H_PANEL_60") || !mode || mode->w != 640 || mode->h != 480 ||
        (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP) != SDL_WINDOW_FULLSCREEN)
        return set_mode(window, mode);

    const int display = SDL_GetWindowDisplayIndex(window);
    const int count = SDL_GetNumDisplayModes(display);
    for (int i = 0; i < count; ++i) {
        SDL_DisplayMode candidate;
        if (SDL_GetDisplayMode(display, i, &candidate) == 0 &&
            candidate.w == mode->w && candidate.h == mode->h && candidate.format == mode->format &&
            candidate.refresh_rate == 60) {
            if (set_mode(window, &candidate) == 0) {
                fputs("portland_start: SDL selected 640x480@60\n", stderr);
                return 0;
            }
            break;
        }
    }
    fputs("portland_start: SDL 640x480@60 unavailable, using the requested mode\n", stderr);
    return set_mode(window, mode);
}

static size_t event_index;
static Uint32 start, play_delay;
static const struct RouteEvent *play;
static const char *weather_keys;
static size_t weather_count, count;
static int route_on_poll;
static int player_ready;
static Uint32 player_delay;
static int vehicle_ready;
static Uint32 vehicle_start, game_ms;

static void start_route(void)
{
    start = SDL_GetTicks();
    play_delay = play_delay_ms();
    play = getenv("RE3_PORTLAND_COMBAT") ? combat : getenv("RE3_PORTLAND_DRIVE") ? drive : walk;
    const char *weather = getenv("RE3_PORTLAND_WEATHER");
    if (!weather && getenv("RE3_PORTLAND_RAIN"))
        weather = "rainy";
    if (weather) {
        for (size_t i = 0; i < SDL_arraysize(weather_inputs); ++i)
            if (SDL_strcmp(weather, weather_inputs[i].name) == 0)
                weather_keys = weather_inputs[i].keys;
        if (!weather_keys) {
            fputs("portland_start: expected sunny, cloudy, rainy or foggy\n", stderr);
            abort();
        }
        weather_count = SDL_strlen(weather_keys) * 2;
        if (play_delay < 7000)
            play_delay = 7000;
    }
    count = SDL_arraysize(intro) + weather_count +
        (play == combat ? SDL_arraysize(combat) : play == drive ? SDL_arraysize(drive) : SDL_arraysize(walk));
}

static void advance_route(void)
{
    if (event_index == count)
        return;
    const size_t play_start = SDL_arraysize(intro) + weather_count;
    const int gameplay_event = event_index >= SDL_arraysize(intro);
    if (route_on_poll && gameplay_event && !player_ready)
        return;
    const size_t first_drive_input = 2;
    const int use_game_clock = route_on_poll && play == drive && event_index >= play_start + first_drive_input;
    if (use_game_clock && !vehicle_ready)
        return;
    struct RouteEvent next;
    if (event_index < SDL_arraysize(intro)) {
        next = intro[event_index];
    } else if (event_index < play_start) {
        const size_t step = event_index - SDL_arraysize(intro);
        next = (struct RouteEvent){21000 + 90 * (Uint32)step, weather_keys[step / 2],
                                  step % 2 ? SDL_KEYUP : SDL_KEYDOWN};
    } else {
        next = play[event_index - play_start];
    }
    const Uint32 target = use_game_clock ? next.ms - drive[first_drive_input].ms + 1000 :
        next.ms + (event_index >= play_start ? play_delay : 0) + (gameplay_event ? player_delay : 0);
    const Uint32 elapsed = use_game_clock ? game_ms - vehicle_start : SDL_GetTicks() - start;
    if (elapsed < target)
        return;

    const Uint32 type = next.type;
    SDL_Event event = {.type = type};
    if (type != SDL_QUIT) {
        event.key.state = type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED;
        event.key.keysym.sym = next.key;
        event.key.keysym.scancode = SDL_GetScancodeFromKey(next.key);
    }
    if (SDL_PushEvent(&event) != 1) {
        fprintf(stderr, "portland_start: SDL event %zu failed\n", event_index);
        abort();
    }

    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        const uint64_t when = (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
        fprintf(stderr, "# route_event=%zu target_ms=%" PRIu32 " monotonic_ns=%" PRIu64 " clock=%s\n",
                event_index, target, when, use_game_clock ? "game" : "wall");
    }
    ++event_index;
}

void SDL_GL_SwapWindow(SDL_Window *window)
{
    static void (*swap)(SDL_Window *);
    static const char *capture_path;
    if (!swap) {
        swap = (void (*)(SDL_Window *))dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
        if (!swap)
            abort();
        if (!play)
            start_route();
        capture_path = getenv("RE3_CAPTURE_PATH");
    }
    if (capture_path && *capture_path && SDL_GetTicks() - start >= 24000 + play_delay) {
        capture(window, capture_path);
        capture_path = NULL;
    }
    swap(window);
    advance_route();
}

int SDL_PollEvent(SDL_Event *event)
{
    static int (*poll)(SDL_Event *);
    if (!poll) {
        poll = (int (*)(SDL_Event *))dlsym(RTLD_NEXT, "SDL_PollEvent");
        if (!poll)
            abort();
    }
    if (route_on_poll)
        advance_route();
    return poll(event);
}

void RE3DiagnosticFrontendReady(void)
{
    if (!play && getenv("RE3_PORTLAND_VULKAN")) {
        start_route();
        route_on_poll = 1;
        fputs("# route_anchor=frontend\n", stderr);
    }
}

void RE3DiagnosticPlayerReady(void)
{
    if (!route_on_poll || player_ready)
        return;

    const Uint32 earliest = SDL_GetTicks() - start + 400;
    const Uint32 first = weather_count ? 21000 : play[0].ms + play_delay;
    if (earliest > first)
        player_delay = earliest - first;
    player_ready = 1;
    fprintf(stderr, "# route_anchor=player_control delay_ms=%" PRIu32 "\n", player_delay);
}

void RE3DiagnosticDriveClock(Uint32 now_ms, int in_vehicle)
{
    if (!route_on_poll || play != drive)
        return;
    game_ms = now_ms;
    if (in_vehicle && !vehicle_ready) {
        vehicle_ready = 1;
        vehicle_start = now_ms;
        fprintf(stderr, "# route_anchor=vehicle game_ms=%" PRIu32 "\n", now_ms);
    }
}
