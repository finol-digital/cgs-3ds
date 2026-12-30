// SPDX-License-Identifier: MIT

#include "input.h"

#include "text.h"

#include <string.h>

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

bool inputText(const char *hint, char *text, size_t size, bool number)
{
    static char typed[2048]; // up to three bytes per character
    SwkbdState keyboard;
    size_t length = size - 1 < sizeof typed / 3 - 1 ? size - 1 : sizeof typed / 3 - 1;
    swkbdInit(&keyboard, number ? SWKBD_TYPE_NUMPAD : SWKBD_TYPE_NORMAL, 2, length);
    if (number)
        swkbdSetNumpadKeys(&keyboard, L'-', 0);
    swkbdSetHintText(&keyboard, hint);
    swkbdSetInitialText(&keyboard, text);
    if (swkbdInputText(&keyboard, typed, sizeof typed) != SWKBD_BUTTON_CONFIRM)
        return false;
    textCopy(text, size, typed, strlen(typed));
    return true;
}

bool selfTestFrame(void)
{
    return true;
}

#else

#include "images.h"

#include <stdio.h>
#include <stdlib.h>

// Keys last one frame and drags twenty; keys of a touch are held throughout it. Each step then
// waits for images to load before the screenshot. The script expects the three built-in games,
// in alphabetical order.
typedef struct {
    const char *name; // of the screenshot
    u32 keys;
    s16 x, y, dragX, dragY; // touch, if x > 0
    s16 circleY;
    const char *text; // typed if this step opens the keyboard
    bool hold; // take the screenshot before the touch ends
} Step;

static const Step s_script[] = {
    {.name = "menu"},
    {.name = "menu-wrapped", .keys = KEY_LEFT},
    {.name = "menu-dragging", .x = 160, .y = 80, .dragX = -45, .hold = true},
    {.name = "menu-swiped"}, // the touch ends, back at the first game
    {.name = "menu-side-tapped", .x = 290, .y = 80},
    {.name = "menu-first", .x = 30, .y = 80},
    {.name = "games-menu", .keys = KEY_START},
    {.name = "games-focused", .keys = KEY_DOWN},
    {.name = "games-delete", .keys = KEY_X}, // but do not
    {.name = "", .keys = KEY_B},
    {.name = "games-menu-selected", .keys = KEY_A},
    {.name = "", .x = 160, .y = 228}, // the bar
    {.name = "", .x = 160, .y = 50},
    {.name = "games-menu-tapped", .x = 160, .y = 50},
    {.name = "dominoes", .keys = KEY_Y},
    {.name = "dominoes-right", .keys = KEY_RIGHT},
    {.name = "", .keys = KEY_X},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "dominoes-minimum", .keys = KEY_A, .text = "8"},
    {.name = "", .keys = KEY_DRIGHT},
    {.name = "dominoes-maximum", .keys = KEY_A, .text = "9"},
    {.name = "dominoes-filtered", .keys = KEY_Y},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_RIGHT},
    {.name = "mahjong", .keys = KEY_Y},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_R},
    {.name = "", .x = 80, .y = 194}, // Cards Explorer
    {.name = "standard-card-tapped", .x = 224, .y = 80},
    {.name = "standard-dragged", .x = 200, .y = 190, .dragY = -140}, // does nothing
    {.name = "standard-back", .keys = KEY_A},
    {.name = "standard-dark-back", .keys = KEY_A},
    {.name = "standard-front", .keys = KEY_A},
    {.name = "standard-next-page", .x = 206, .y = 228},
    {.name = "standard-page-wrapped", .keys = KEY_L},
    {.name = "", .keys = KEY_L},
    {.name = "standard-last-page", .keys = KEY_L},
    {.name = "standard-page-up", .keys = KEY_DUP},
    {.name = "standard-page-down", .keys = KEY_DDOWN},
    {.name = "standard-search", .x = 160, .y = 16, .text = "ace of"},
    {.name = "standard-search-flags", .keys = KEY_Y, .text = "suit=12 rank:king"},
    {.name = "standard-search-none", .keys = KEY_Y, .text = "nothing"},
    {.name = "", .keys = KEY_Y, .text = ""},
    {.name = "filter", .x = 300, .y = 16},
    {.name = "filter-down", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DRIGHT},
    {.name = "filter-choice", .keys = KEY_A},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "", .keys = KEY_DDOWN},
    {.name = "filter-choices", .keys = KEY_A},
    {.name = "standard-filtered", .x = 240, .y = 225},
    {.name = "", .keys = KEY_X},
    {.name = "filter-end", .x = 160, .y = 190, .dragY = -160},
    {.name = "", .keys = KEY_X},
    {.name = "filter-clear", .keys = KEY_UP}, // not for the question
    {.name = "filter-cleared", .x = 220, .y = 140},
    {.name = "filter-spanish", .x = 204, .y = 107},
    {.name = "standard-spanish", .keys = KEY_Y},
    {.name = "standard-spanish-search", .keys = KEY_Y, .text = "corazones"},
    {.name = "", .keys = KEY_Y, .text = ""},
    {.name = "", .keys = KEY_X},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "filter-japanese", .x = 154, .y = 135},
    {.name = "standard-japanese", .keys = KEY_Y},
    {.name = "", .keys = KEY_X},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "filter-korean", .x = 220, .y = 135},
    {.name = "standard-korean", .keys = KEY_Y},
    {.name = "", .keys = KEY_X},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "filter-russian", .x = 162, .y = 163},
    {.name = "standard-russian", .keys = KEY_Y},
    {.name = "", .keys = KEY_X},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "filter-chinese", .x = 70, .y = 191},
    {.name = "standard-chinese", .keys = KEY_Y},
    {.name = "menu-chinese", .x = 20, .y = 16}, // still at the same game
    {.name = "", .x = 80, .y = 194},
    {.name = "", .keys = KEY_X},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "filter-console-language", .x = 60, .y = 107},
    {.name = "standard-unfiltered", .keys = KEY_Y},
    {.name = "games-explorer", .keys = KEY_START},
    {.name = "games-closed", .keys = KEY_B},
    {.name = "", .x = 30, .y = 228}, // Games
    {.name = "", .keys = KEY_UP},
    {.name = "games-switched", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_A},
    {.name = "", .x = 20, .y = 16}, // the back button

    {.name = "table-dealt", .x = 240, .y = 194}, // Single-player
    {.name = "table-drew", .keys = KEY_A},
    {.name = "table-dragging", .x = 30, .y = 40, .dragX = 100, .dragY = 30, .hold = true},
    {.name = "table-dragged"}, // the touch ends
    {.name = "table-flipped", .keys = KEY_Y},
    {.name = "table-hand-to-table", .x = 160, .y = 205, .dragX = -25, .dragY = -118},
    {.name = "table-rotated", .keys = KEY_X},
    {.name = "table-to-hand", .x = 130, .y = 65, .dragX = 100, .dragY = 140},
    {.name = "table-stack-moved", .keys = KEY_L, .x = 30, .y = 40, .dragX = 200, .dragY = 60},
    {.name = "table-turned-over", .keys = KEY_L | KEY_Y},
    {.name = "table-shuffled", .keys = KEY_R},
    {.name = "table-selected-hand", .keys = KEY_DOWN},
    {.name = "table-played", .keys = KEY_A},
    {.name = "table-panned", .circleY = -150},
    {.name = "table-menu", .keys = KEY_B},
    {.name = "table-dealt-again", .x = 160, .y = 139}, // rows are 38 pixels high, from y = 6
    {.name = "", .keys = KEY_B},
    {.name = "table-die", .x = 160, .y = 63},
    {.name = "table-die-rolled", .keys = KEY_A},
    {.name = "table-die-dragged", .x = 160, .y = 51, .dragX = -60, .dragY = 60},
    {.name = "", .keys = KEY_B},
    {.name = "table-die-2", .x = 160, .y = 63},
    {.name = "", .keys = KEY_Y},
    {.name = "", .keys = KEY_A},
    {.name = "table-d8", .keys = KEY_L},
    {.name = "", .keys = KEY_B},
    {.name = "table-counter", .x = 160, .y = 101},
    {.name = "", .keys = KEY_A},
    {.name = "", .keys = KEY_L | KEY_A},
    {.name = "table-counted", .keys = KEY_L | KEY_A},
    {.name = "", .keys = KEY_B},
    {.name = "", .x = 160, .y = 63},
    {.name = "table-die-removed", .keys = KEY_X},
    {.name = "", .keys = KEY_START},
    {.name = "table-left", .x = 160, .y = 215},
    {.name = "table-continued", .x = 160, .y = 80},
    {.name = "", .keys = KEY_B},
    {.name = "table-decks", .x = 160, .y = 177},
    {.name = "table-other-deck", .x = 160, .y = 101}, // the second of four rows, from y = 44
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 160, .y = 215},
    {.name = "", .keys = KEY_LEFT},
    {.name = "table-mahjong", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 160, .y = 215},
    {.name = "", .keys = KEY_LEFT},
    {.name = "table-dominoes", .keys = KEY_A},
    {.name = "table-dominoes-played", .x = 160, .y = 205, .dragY = -120},
    {.name = "table-dominoes-stats", .keys = KEY_SELECT},
    {.name = "", .keys = KEY_SELECT},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 160, .y = 215},
    {.name = "", .keys = KEY_Y},
    {.name = "", .keys = KEY_X},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "filter-russian", .x = 162, .y = 163},
    {.name = "", .keys = KEY_Y},
    {.name = "menu-russian", .keys = KEY_B},
    {.name = "", .keys = KEY_A},
    {.name = "table-russian", .x = 160, .y = 80}, // continue
    {.name = "", .keys = KEY_START},
    {.name = "table-russian-decks", .x = 160, .y = 177},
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
    if (step->x > 0 && (s_stepFrame < 20 || step->hold)) {
        int moved = s_stepFrame < 19 ? s_stepFrame : 19;
        input->held = KEY_TOUCH | step->keys;
        input->down = s_stepFrame == 0 ? KEY_TOUCH : 0;
        input->touch.px = step->x + step->dragX * moved / 19;
        input->touch.py = step->y + step->dragY * moved / 19;
    }
    if (s_stepFrame < 40)
        input->circle.dy = step->circleY;
}

bool inputText(const char *hint, char *text, size_t size, bool number)
{
    (void)hint;
    (void)number;
    const char *typed = s_step < sizeof s_script / sizeof *s_script ? s_script[s_step].text : NULL;
    if (typed)
        textCopy(text, size, typed, strlen(typed));
    return typed != NULL;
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
