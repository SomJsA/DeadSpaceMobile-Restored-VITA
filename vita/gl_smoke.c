/* Exercise vitaGL's color surface without game data. */
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <vitaGL.h>

enum { WIDTH = 960, HEIGHT = 544, CENTRE = 4, SWAPS = 3 };
static const GLint probes[][2] = {
    {8, 8}, {WIDTH / 2, 8}, {WIDTH - 10, 8},
    {8, 300}, {WIDTH / 2, 300}, {WIDTH - 10, 300},
    {8, HEIGHT - 9}, {WIDTH / 2, HEIGHT - 9}, {WIDTH - 10, HEIGHT - 9},
};
enum { PROBE_COUNT = sizeof(probes) / sizeof(probes[0]) };

static void read_pixels(GLubyte result[PROBE_COUNT][4]) {
    glFinish();
    for (size_t i = 0; i < PROBE_COUNT; ++i) {
        glReadPixels(probes[i][0], probes[i][1], 1, 1,
                     GL_RGBA, GL_UNSIGNED_BYTE, result[i]);
    }
}

static int rgba_matches(const GLubyte actual[4], const GLubyte expected[4]) {
    /* Allow one unit of quantization on color channels. Require opaque alpha. */
    return abs(actual[0] - expected[0]) <= 1 &&
           abs(actual[1] - expected[1]) <= 1 &&
           abs(actual[2] - expected[2]) <= 1 && actual[3] == expected[3];
}

int main(void) {
    FILE *report = fopen("ux0:data/dsmr-gl-smoke.txt", "w");
    if (report == NULL) {
        return 1;
    }

    /* The return value indicates a resolution fallback. */
    const GLboolean fallback = vglInitExtended(8 * 1024 * 1024, WIDTH, HEIGHT,
                                                16 * 1024 * 1024,
                                                SCE_GXM_MULTISAMPLE_NONE);
    const GLubyte texture[] = {
        255, 0, 0, 255,    0, 255, 0, 255,
        0, 0, 255, 255,    255, 255, 255, 255,
    };
    GLuint name = 0;
    glGenTextures(1, &name);
    glBindTexture(GL_TEXTURE_2D, name);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, texture);

    GLubyte before[PROBE_COUNT][4] = {{0}};
    glViewport(0, 0, WIDTH, HEIGHT);
    glClearColor(0.05f, 0.10f, 0.20f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    read_pixels(before);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, WIDTH, HEIGHT, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnable(GL_TEXTURE_2D);
    glBegin(GL_TRIANGLES);
    glTexCoord2f(0, 0);
    glVertex2f(280, 120);
    glTexCoord2f(1, 0);
    glVertex2f(680, 120);
    glTexCoord2f(0.5f, 1);
    glVertex2f(WIDTH / 2, 420);
    glEnd();
    GLubyte after[PROBE_COUNT][4] = {{0}};
    read_pixels(after);

    const GLubyte background[] = {13, 25, 51, 255};
    const GLubyte green[] = {0, 255, 0, 255};
    int pixels_ok = 1;
    for (size_t i = 0; i < PROBE_COUNT; ++i) {
        const GLubyte *expected = i == CENTRE ? green : background;
        if (!rgba_matches(before[i], background) || !rgba_matches(after[i], expected)) {
            pixels_ok = 0;
        }
    }

    for (int i = 0; i < SWAPS; ++i) {
        vglSwapBuffers(GL_FALSE);
        sceKernelDelayThread(50000);
    }
    glDeleteTextures(1, &name);
    const GLenum error = glGetError();
    const int passed = name != 0 && pixels_ok && error == GL_NO_ERROR;
    fprintf(report, "pass=%d pixels_ok=%d gl_error=0x%04x display_fallback=%u swap_requests=%d\n",
            passed, pixels_ok, (unsigned)error, (unsigned)fallback, SWAPS);
    for (size_t i = 0; i < PROBE_COUNT; ++i) {
        fprintf(report, "xy=%d,%d before=%d,%d,%d,%d after=%d,%d,%d,%d\n",
                probes[i][0], probes[i][1], before[i][0], before[i][1], before[i][2], before[i][3],
                after[i][0], after[i][1], after[i][2], after[i][3]);
    }
    return fclose(report) == 0 && passed ? 0 : 2;
}
