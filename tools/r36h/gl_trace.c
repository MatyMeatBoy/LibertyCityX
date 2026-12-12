#define _GNU_SOURCE
#include <dlfcn.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The packaged GL loaders resolve functions dynamically. Wrap only the
 * requested entry points and accumulate their work on the render thread. */
typedef void (*GlProc)(void);

struct Frame {
    uint64_t begin_ns, swap_ns, copy_ns, compile_ns, link_ns;
    unsigned copies, compiles, links, draws;
};

enum { CAPACITY = 32768 };
static struct Frame frames[CAPACITY], pending;
static size_t count, rejected;
static const char *path;
static uint64_t origin;
static char renderer[128], version[128];

static uint64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static uint64_t span_ns(uint64_t start)
{
    uint64_t end = now_ns();
    return start && end >= start ? end - start : 0;
}

static void (*copy_texture)(unsigned, int, int, int, int, int, int, int);
static void (*compile_shader)(unsigned);
static void (*link_program)(unsigned);
static void (*get_shader_iv)(unsigned, unsigned, int *);
static void (*get_program_iv)(unsigned, unsigned, int *);
static void (*draw_elements)(unsigned, int, unsigned, const void *);
static void (*draw_arrays)(unsigned, int, int);
static const unsigned char *(*get_string)(unsigned);

static void count_copy(unsigned target, int level, int xoffset, int yoffset,
                       int x, int y, int width, int height)
{
    uint64_t start = now_ns();
    copy_texture(target, level, xoffset, yoffset, x, y, width, height);
    pending.copies++;
    pending.copy_ns += span_ns(start);
}

static void count_compile(unsigned shader)
{
    uint64_t start = now_ns();
    compile_shader(shader);
    pending.compiles++;
    pending.compile_ns += span_ns(start);
}

static void count_link(unsigned program)
{
    uint64_t start = now_ns();
    link_program(program);
    pending.links++;
    pending.link_ns += span_ns(start);
}

static void time_shader_status(unsigned shader, unsigned name, int *value)
{
    const uint64_t start = name == 0x8b81 ? now_ns() : 0; // GL_COMPILE_STATUS
    get_shader_iv(shader, name, value);
    if (start)
        pending.compile_ns += span_ns(start);
}

static void time_program_status(unsigned program, unsigned name, int *value)
{
    const uint64_t start = name == 0x8b82 ? now_ns() : 0; // GL_LINK_STATUS
    get_program_iv(program, name, value);
    if (start)
        pending.link_ns += span_ns(start);
}

static void count_draw_elements(unsigned mode, int elements, unsigned type, const void *indices)
{
    draw_elements(mode, elements, type, indices);
    pending.draws++;
}

static void count_draw_arrays(unsigned mode, int first, int vertices)
{
    draw_arrays(mode, first, vertices);
    pending.draws++;
}

static GlProc wrap(const char *name, GlProc proc)
{
    if (!origin || !proc)
        return proc;

    // Use the declared type of each original function when forwarding.
#define WRAP(gl_name, original, wrapper) \
    if (strcmp(name, gl_name) == 0) { \
        if (proc == (GlProc)wrapper) \
            return proc; \
        original = (__typeof__(original))proc; \
        return (GlProc)wrapper; \
    }
    WRAP("glCopyTexSubImage2D", copy_texture, count_copy)
    WRAP("glCompileShader", compile_shader, count_compile)
    WRAP("glLinkProgram", link_program, count_link)
    WRAP("glGetShaderiv", get_shader_iv, time_shader_status)
    WRAP("glGetProgramiv", get_program_iv, time_program_status)
    WRAP("glDrawElements", draw_elements, count_draw_elements)
    WRAP("glDrawArrays", draw_arrays, count_draw_arrays)
#undef WRAP
    if (strcmp(name, "glGetString") == 0)
        get_string = (__typeof__(get_string))proc;
    return proc;
}

void *SDL_GL_GetProcAddress(const char *name)
{
    static void *(*next)(const char *);
    if (!next)
        next = (__typeof__(next))dlsym(RTLD_NEXT, "SDL_GL_GetProcAddress");
    return next ? (void *)wrap(name, (GlProc)next(name)) : NULL;
}

GlProc glfwGetProcAddress(const char *name)
{
    static GlProc (*next)(const char *);
    if (!next)
        next = (__typeof__(next))dlsym(RTLD_NEXT, "glfwGetProcAddress");
    return next ? wrap(name, next(name)) : NULL;
}

static void copy_gl_string(char *buffer, size_t capacity, unsigned name)
{
    const unsigned char *value = get_string(name);
    if (value) {
        const char *text = (const char *)value;
        snprintf(buffer, capacity, "%.*s", (int)strcspn(text, "\r\n"), text);
    }
}

static void observe_swap(void (*next)(void *), void *window)
{
    if (!next)
        abort();
    if (!origin) {
        next(window);
        return;
    }
    if (!count && get_string) {
        copy_gl_string(renderer, sizeof(renderer), 0x1f01); // GL_RENDERER
        copy_gl_string(version, sizeof(version), 0x1f02);   // GL_VERSION
    }
    const uint64_t begin = now_ns();
    next(window);
    if (count == CAPACITY || begin < origin) {
        rejected++;
    } else {
        pending.begin_ns = begin - origin;
        pending.swap_ns = span_ns(begin);
        frames[count++] = pending;
    }
    pending = (struct Frame){0};
}

void SDL_GL_SwapWindow(void *window)
{
    static void (*next)(void *);
    if (!next)
        next = (__typeof__(next))dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
    observe_swap(next, window);
}

void glfwSwapBuffers(void *window)
{
    static void (*next)(void *);
    if (!next)
        next = (__typeof__(next))dlsym(RTLD_NEXT, "glfwSwapBuffers");
    observe_swap(next, window);
}

__attribute__((constructor))
static void start_trace(void)
{
    path = getenv("RE3_GL_TRACE");
    origin = path && *path ? now_ns() : 0;
}

__attribute__((destructor))
static void finish_trace(void)
{
    if (!origin)
        return;
    FILE *file = fopen(path, "wx");
    if (!file) {
        perror("RE3_GL_TRACE");
        return;
    }
    fprintf(file, "# re3 gl trace v1 origin_ns=%" PRIu64 "\n", origin);
    fprintf(file, "# renderer=%s\n# version=%s\n", renderer, version);
    fputs("begin_ns,swap_ns,copy_calls,copy_ns,compile_calls,compile_ns,link_calls,link_ns,draw_calls\n", file);
    for (size_t i = 0; i < count; i++) {
        const struct Frame *f = &frames[i];
        fprintf(file, "%" PRIu64 ",%" PRIu64 ",%u,%" PRIu64 ",%u,%" PRIu64 ",%u,%" PRIu64 ",%u\n",
                f->begin_ns, f->swap_ns, f->copies, f->copy_ns,
                f->compiles, f->compile_ns, f->links, f->link_ns, f->draws);
    }
    fprintf(file, "# samples=%zu rejected=%zu\n", count, rejected);
    if (ferror(file))
        fputs("RE3_GL_TRACE: write failed\n", stderr);
    if (fclose(file) != 0)
        perror("RE3_GL_TRACE");
}
