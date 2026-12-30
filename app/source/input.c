// SPDX-License-Identifier: MIT

#include "input.h"

#ifndef SELFTEST

void inputRead(Input *input)
{
    hidScanInput();
    input->down = hidKeysDown();
    input->held = hidKeysHeld();
    input->repeat = hidKeysDownRepeat();
    hidTouchRead(&input->touch);
    hidCircleRead(&input->circle);
}

bool selfTestFrame(void)
{
    return true;
}

#else

#include "images.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Keys last one frame and drags ten. Each step then waits for images to load before the
// screenshot. The script expects the three built-in games, listed alphabetically.
typedef struct {
    const char *name; // of the screenshot
    u32 keys;
    s16 x, y, dragY; // touch, if x > 0
    s16 circleY;
} Step;

static const Step s_script[] = {
    {"list", 0, 0, 0, 0, 0},
    {"dominoes", KEY_A, 0, 0, 0, 0},
    {"dominoes-right", KEY_RIGHT, 0, 0, 0, 0},
    {"", KEY_B, 0, 0, 0, 0},
    {"", KEY_DOWN, 0, 0, 0, 0},
    {"mahjong", KEY_A, 0, 0, 0, 0},
    {"", KEY_B, 0, 0, 0, 0},
    {"standard-tapped", 0, 100, 130, 0, 0}, // third row of the list
    {"standard-card-tapped", 0, 200, 80, 0, 0},
    {"standard-scrolled", 0, 200, 200, -150, 0},
    {"standard-back", KEY_Y, 0, 0, 0, 0},
    {"standard-dark-back", KEY_Y, 0, 0, 0, 0},
    {"", KEY_Y, 0, 0, 0, 0},
    {"standard-large", KEY_A, 0, 0, 0, 0},
    {"standard-large-panned", 0, 0, 0, 0, -150},
    {"standard-end", KEY_R, 0, 0, 0, 0},
    {"standard-stats", KEY_SELECT, 0, 0, 0, 0},
};

static unsigned s_step;
static int s_stepFrame;

void inputRead(Input *input)
{
    memset(input, 0, sizeof *input);
    hidScanInput();
    if (s_step >= sizeof s_script / sizeof *s_script)
        return;
    const Step *step = &s_script[s_step];
    if (s_stepFrame == 0)
        input->down = input->repeat = input->held = step->keys;
    if (step->x > 0 && s_stepFrame < 10) {
        input->held = KEY_TOUCH;
        input->down = s_stepFrame == 0 ? KEY_TOUCH : 0;
        input->touch.px = step->x;
        input->touch.py = step->y + step->dragY * s_stepFrame / 9;
    }
    if (s_stepFrame < 40)
        input->circle.dy = step->circleY;
}

// Framebuffers are stored in columns, bottom to top, as BGR.
static void screenshot(gfxScreen_t screen, const char *name)
{
    char path[96];
    snprintf(path, sizeof path, "sdmc:/cgs-3ds/shot-%02u-%s-%s.ppm", s_step, name,
             screen == GFX_TOP ? "top" : "bottom");
    u16 height, width;
    const u8 *pixels = gfxGetFramebuffer(screen, GFX_LEFT, &height, &width);
    u8 *out = malloc(width * height * 3);
    FILE *file = out ? fopen(path, "wb") : NULL;
    if (file) {
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++) {
                const u8 *p = pixels + (x * height + height - 1 - y) * 3;
                u8 *o = out + (y * width + x) * 3;
                o[0] = p[2];
                o[1] = p[1];
                o[2] = p[0];
            }
        fprintf(file, "P6\n%d %d\n255\n", width, height);
        fwrite(out, 1, width * height * 3, file);
        fclose(file);
    }
    free(out);
}

bool selfTestFrame(void)
{
    if (++s_stepFrame < 60 || (imagesBusy() && s_stepFrame < 600))
        return true;
    // Both framebuffers hold the settled picture by now.
    const char *name = s_script[s_step].name;
    if (*name) {
        screenshot(GFX_TOP, name);
        screenshot(GFX_BOTTOM, name);
    }
    s_stepFrame = 0;
    return ++s_step < sizeof s_script / sizeof *s_script;
}

#endif
