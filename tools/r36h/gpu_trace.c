#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

enum {
    QUERY_COUNT = 8,
    CAPACITY = 18000,
    TIME_ELAPSED_EXT = 0x88bf,
    QUERY_RESULT_EXT = 0x8866,
    QUERY_RESULT_AVAILABLE_EXT = 0x8867,
    GPU_DISJOINT_EXT = 0x8fbb,
};

struct Query {
    unsigned id;
    uint64_t begin_ns;
    uint64_t submit_ns;
    int invalid;
};

struct Sample {
    uint64_t begin_ns, submit_ns, gpu_ns;
};

static const char *path;
static SDL_GLContext context;
static int initialized, enabled;
static struct Query queries[QUERY_COUNT], *active;
static struct Sample samples[CAPACITY];
static size_t used, disjoint, saturated;
static void (*begin_query)(unsigned, unsigned);
static void (*end_query)(unsigned);
static void (*query_value)(unsigned, unsigned, unsigned *);
static void (*query_time)(unsigned, unsigned, uint64_t *);
static void (*get_int)(unsigned, int *);

static uint64_t now_ns(void)
{
    struct timespec ts = {0};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static int start_queries(SDL_GLContext current)
{
    if (!current || !SDL_GL_ExtensionSupported("GL_EXT_disjoint_timer_query"))
        return 0;
    void (*gen_queries)(int, unsigned *) =
        (__typeof__(gen_queries))SDL_GL_GetProcAddress("glGenQueriesEXT");
    begin_query = (__typeof__(begin_query))SDL_GL_GetProcAddress("glBeginQueryEXT");
    end_query = (__typeof__(end_query))SDL_GL_GetProcAddress("glEndQueryEXT");
    query_value = (__typeof__(query_value))SDL_GL_GetProcAddress("glGetQueryObjectuivEXT");
    query_time = (__typeof__(query_time))SDL_GL_GetProcAddress("glGetQueryObjectui64vEXT");
    get_int = (__typeof__(get_int))SDL_GL_GetProcAddress("glGetIntegerv");
    if (!gen_queries || !begin_query || !end_query || !query_value || !query_time || !get_int)
        return 0;

    unsigned names[QUERY_COUNT] = {0};
    gen_queries(QUERY_COUNT, names);
    for (size_t i = 0; i < QUERY_COUNT; ++i) {
        if (!names[i])
            return 0;
        queries[i].id = names[i];
    }
    return 1;
}

static void poll_queries(void)
{
    int invalid = 0;
    get_int(GPU_DISJOINT_EXT, &invalid);
    for (size_t i = 0; i < QUERY_COUNT; ++i) {
        struct Query *q = &queries[i];
        if (!q->submit_ns)
            continue;
        q->invalid |= invalid;
        unsigned available = 0;
        query_value(q->id, QUERY_RESULT_AVAILABLE_EXT, &available);
        if (!available)
            continue;
        if (q->invalid) {
            ++disjoint;
        } else if (used < CAPACITY) {
            uint64_t duration = 0;
            query_time(q->id, QUERY_RESULT_EXT, &duration);
            samples[used++] = (struct Sample){q->begin_ns, q->submit_ns, duration};
        } else {
            ++saturated;
        }
        q->submit_ns = 0;
        q->invalid = 0;
    }
    for (size_t i = 0; i < QUERY_COUNT; ++i) {
        if (!queries[i].submit_ns) {
            active = &queries[i];
            active->begin_ns = now_ns();
            begin_query(TIME_ELAPSED_EXT, active->id);
            return;
        }
    }
    ++saturated;
}

void SDL_GL_SwapWindow(SDL_Window *window)
{
    static void (*swap)(SDL_Window *);
    if (!swap) {
        swap = (__typeof__(swap))dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
        if (!swap)
            abort();
    }
    if (path && !initialized) {
        initialized = 1;
        context = SDL_GL_GetCurrentContext();
        enabled = start_queries(context);
        fprintf(stderr, "# GPU timer query supported=%d\n", enabled);
    }
    if (enabled && SDL_GL_GetCurrentContext() != context) {
        enabled = 0;
        fputs("# GPU timer stopped after SDL context change\n", stderr);
    }
    if (enabled && active) {
        end_query(TIME_ELAPSED_EXT);
        active->submit_ns = now_ns();
        active = NULL;
    }
    swap(window);
    if (enabled)
        poll_queries();
}

__attribute__((constructor))
static void read_path(void)
{
    path = getenv("RE3_GPU_TRACE");
    if (path && !*path)
        path = NULL;
}

__attribute__((destructor))
static void write_trace(void)
{
    if (!path || !used)
        return;
    FILE *output = fopen(path, "wx");
    if (!output) {
        perror("RE3_GPU_TRACE");
        return;
    }
    fputs("begin_ns,submit_ns,gpu_ns\n", output);
    for (size_t i = 0; i < used; ++i) {
        const struct Sample *s = &samples[i];
        fprintf(output, "%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
                s->begin_ns, s->submit_ns, s->gpu_ns);
    }
    fprintf(output, "# samples=%zu disjoint=%zu saturated=%zu\n", used, disjoint, saturated);
    if (fclose(output) != 0)
        perror("RE3_GPU_TRACE");
}
