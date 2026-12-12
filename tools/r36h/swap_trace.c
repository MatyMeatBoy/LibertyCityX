#define _GNU_SOURCE
#include <dlfcn.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* Both shipped builds swap from one render thread. Store samples in RAM so
 * the measurement adds no SD writes while the game is running. */
enum { CAPACITY = 65536 };

struct SwapSample {
    uint64_t begin_ns;
    uint64_t end_ns;
    const char *api;
};

static struct SwapSample samples[CAPACITY];
static size_t count;
static size_t rejected;
static const char *trace_path;
static uint64_t origin_ns;
static void (*sdl_swap)(void *);
static void (*glfw_swap)(void *);

static uint64_t monotonic_ns(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0;
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;
}

__attribute__((constructor))
static void start_trace(void)
{
    trace_path = getenv("RE3_SWAP_TRACE");
    origin_ns = trace_path && *trace_path ? monotonic_ns() : 0;
}

__attribute__((destructor))
static void finish_trace(void)
{
    if (!origin_ns)
        return;

    FILE *trace = fopen(trace_path, "wx");
    if (!trace) {
        perror("RE3_SWAP_TRACE");
        return;
    }

    fprintf(trace, "# re3 swap trace v1 origin_ns=%" PRIu64 "\n", origin_ns);
    fprintf(trace, "api,begin_ns,end_ns\n");
    for (size_t i = 0; i < count; ++i) {
        const struct SwapSample *sample = &samples[i];
        fprintf(trace, "%s,%" PRIu64 ",%" PRIu64 "\n",
                sample->api, sample->begin_ns, sample->end_ns);
    }
    fprintf(trace, "# samples=%zu rejected=%zu\n", count, rejected);
    if (ferror(trace))
        fputs("RE3_SWAP_TRACE: write failed\n", stderr);
    if (fclose(trace) != 0)
        perror("RE3_SWAP_TRACE");
}

static void observe_swap(void (*swap)(void *), void *window, const char *api)
{
    if (!swap) {
        fprintf(stderr, "RE3_SWAP_TRACE: cannot resolve %s\n", api);
        abort();
    }
    if (!origin_ns) {
        swap(window);
        return;
    }
    if (count == CAPACITY) {
        ++rejected;
        swap(window);
        return;
    }

    const uint64_t begin = monotonic_ns();
    swap(window);
    const uint64_t end = monotonic_ns();
    if (begin < origin_ns || end < begin) {
        ++rejected;
        return;
    }
    samples[count++] = (struct SwapSample){begin - origin_ns, end - origin_ns, api};
}

void SDL_GL_SwapWindow(void *window)
{
    if (!sdl_swap)
        sdl_swap = (void (*)(void *))dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
    observe_swap(sdl_swap, window, "SDL_GL_SwapWindow");
}

void glfwSwapBuffers(void *window)
{
    if (!glfw_swap)
        glfw_swap = (void (*)(void *))dlsym(RTLD_NEXT, "glfwSwapBuffers");
    observe_swap(glfw_swap, window, "glfwSwapBuffers");
}
