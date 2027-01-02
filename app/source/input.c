// SPDX-License-Identifier: MIT

#include "input.h"

#include "text.h"
#include "triggers.h"

#include <stdlib.h>
#include <string.h>

#ifndef SELFTEST

void inputRead(Input *input)
{
    hidScanInput();
    input->down = hidKeysDown();
    input->held = hidKeysHeld();
    input->repeat = hidKeysDownRepeat();
    static u32 before;
    u32 triggers = triggersHeld();
    input->held |= triggers;
    input->down |= triggers & ~before;
    before = triggers;
    hidTouchRead(&input->touch);
    hidCircleRead(&input->circle);
}

bool inputLines(const char *hint, char *text, size_t size)
{
    char *typed = malloc(size);
    if (!typed)
        return false;
    SwkbdState keyboard;
    swkbdInit(&keyboard, SWKBD_TYPE_NORMAL, 2, size - 1 < INPUT_LINES_MAX ? size - 1 : INPUT_LINES_MAX);
    swkbdSetFeatures(&keyboard, SWKBD_MULTILINE);
    swkbdSetHintText(&keyboard, hint);
    swkbdSetInitialText(&keyboard, text);
    bool confirmed = swkbdInputText(&keyboard, typed, size) == SWKBD_BUTTON_CONFIRM;
    if (confirmed)
        textCopy(text, size, typed, strlen(typed));
    free(typed);
    return confirmed;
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

#define SHAKE 600        // in units of about 1/512 g, by which the console has to be moved faster than usual
#define SHAKE_FRAMES 90  // until it can be shaken again

static bool s_shaking;
static float s_usual[3]; // mostly gravity
static int s_shakeWait;

void inputEnableShaking(bool enable)
{
    if (enable == s_shaking)
        return;
    if (enable)
        s_shaking = R_SUCCEEDED(HIDUSER_EnableAccelerometer());
    else
        s_shaking = R_FAILED(HIDUSER_DisableAccelerometer());
    s_shakeWait = SHAKE_FRAMES; // until the usual values are known
}

bool inputShaken(void)
{
    accelVector now;
    if (!s_shaking)
        return false;
    hidAccelRead(&now);
    const float values[] = {now.x, now.y, now.z};
    float square = 0;
    for (int i = 0; i < 3; i++) {
        float change = values[i] - s_usual[i];
        square += change * change;
        s_usual[i] += change / (s_shakeWait > 0 ? 8 : 60);
    }
    if (s_shakeWait > 0) {
        s_shakeWait--;
        return false;
    }
    if (square < SHAKE * SHAKE)
        return false;
    s_shakeWait = SHAKE_FRAMES;
    return true;
}

bool selfTestFrame(void)
{
    return true;
}

#else

#include "images.h"

#include <stdio.h>

// Keys last one frame and drags twenty; keys of a touch are held throughout it. Each step then
// waits for images to load before the screenshot. The script expects the three built-in games,
// in alphabetical order.
typedef struct {
    const char *name; // of the screenshot
    u32 keys;
    s16 x, y, dragX, dragY; // touch, if x > 0
    s16 circleY;
    s16 circleX;
    bool shake, l, r; // L or R is held throughout, for the Circle Pad
    const char *text; // typed if this step opens the keyboard
    bool hold; // take the screenshot before the touch ends
    u16 wait;  // more frames before the screenshot, for downloads
} Step;

#ifdef SELFTEST_ONLINE

// First with tests/online_peer.c as the host on port 17778, then with another one that joins. The delays between
// steps are too short for all of what the peer does, so some just wait.
#define WAIT {.name = ""}, {.name = ""}
static const Step s_script[] = {
    {.name = "", .keys = KEY_LEFT},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_UP},
    {.name = "lobby-name", .keys = KEY_A, .text = "Tester"},
    WAIT,
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_DOWN},
    {.name = "lobby-no-address", .keys = KEY_A, .text = "nowhere"},
    {.name = "", .keys = KEY_UP},
    {.name = "join-asks-hand", .keys = KEY_A},
    {.name = "join-dealt", .keys = KEY_A},
    {.name = "join-players", .x = 300, .y = 60},
    {.name = "join-1"},
    {.name = "join-2"},
    {.name = "join-3"},
    {.name = "join-dragging", .x = 180, .y = 212, .dragX = -110, .dragY = -60, .hold = true},
    {.name = "join-dragged"},
    WAIT,
    {.name = "join-4"},
    {.name = "", .keys = KEY_START},
    {.name = "join-leave-asks", .x = 230, .y = 42},
    {.name = "join-left", .keys = KEY_A},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_A, .text = "127.0.0.1:17778"},
    {.name = "join-by-address"},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 230, .y = 42},
    {.name = "", .keys = KEY_A},
    {.name = "host-asks", .keys = KEY_A},
    {.name = "host-loaded", .keys = KEY_A},
    {.name = "host-dealt", .keys = KEY_A},
    {.name = "host-players", .x = 300, .y = 60},
    {.name = "host-1"},
    {.name = "host-2"},
    {.name = "host-3"},
    {.name = "host-4"},
    {.name = "host-5"},
    {.name = "host-6"},
    {.name = "host-7"},
    {.name = "host-8"},
    {.name = "host-9"},
    {.name = "", .keys = KEY_START},
    {.name = "host-restart-asks", .x = 230, .y = 216},
    {.name = "host-restarted", .keys = KEY_A},
    {.name = "", .keys = KEY_A},
    {.name = "", .keys = KEY_A},
    {.name = "host-again"},
    {.name = "", .keys = KEY_START},
    {.name = "host-leave-asks", .x = 230, .y = 42},
    {.name = "host-left", .keys = KEY_A},
    {.name = "menu", .keys = KEY_B},
};

#elif defined(SELFTEST_DOWNLOAD)

// With the three built-in games, and a server that has the API of CGS Games.
static const Step s_script[] = {
    {.name = "", .keys = KEY_START},
    {.name = "games-add", .keys = KEY_Y},
    {.name = "", .keys = KEY_DOWN},
    {.name = "download-error", .keys = KEY_A, .text = "example.com/none.json", .wait = 300},
    {.name = "", .keys = KEY_A},
    {.name = "", .keys = KEY_Y},
    {.name = "", .keys = KEY_DOWN},
    {.name = "download-url", .keys = KEY_A, .text = "www.cardgamesimulator.com/games/Mahjong/cgs.json", .wait = 120},
    {.name = "download-updated", .wait = 900}, // the built-in game
    {.name = "games-updated", .keys = KEY_A},
    {.name = "games-update", .keys = KEY_X, .wait = 60},
    {.name = "download-stopped", .x = 20, .y = 12, .wait = 120},
    {.name = "", .keys = KEY_Y},
    {.name = "store", .keys = KEY_A, .wait = 300},
    {.name = "store-page", .keys = KEY_R, .wait = 300},
    {.name = "", .keys = KEY_L},
    {.name = "store-tapped", .x = 160, .y = 80, .wait = 200},
    {.name = "", .keys = KEY_UP},
    {.name = "store-downloading", .keys = KEY_A, .wait = 300},
    {.name = "store-downloaded", .wait = 3600},
    {.name = "store-installed", .keys = KEY_A},
    {.name = "games-downloaded", .x = 20, .y = 12},
    {.name = "", .keys = KEY_A},
    {.name = "explorer-downloaded", .keys = KEY_Y},
};

#elif !defined(SELFTEST_TABLE)

static const Step s_script[] = {
    {.name = "menu"},
    {.name = "menu-wrapped", .keys = KEY_LEFT},
    {.name = "menu-dragging", .x = 160, .y = 80, .dragX = -45, .hold = true},
    {.name = "menu-swiped"}, // the touch ends, back at the first game
    {.name = "menu-side-tapped", .x = 290, .y = 80},
    {.name = "menu-first", .x = 30, .y = 80},
    {.name = "games-menu", .keys = KEY_START},
    {.name = "games-focused", .keys = KEY_DOWN},
    {.name = "games-delete", .keys = KEY_R}, // but do not
    {.name = "", .keys = KEY_B},
    {.name = "games-delete-tapped", .x = 300, .y = 12},
    {.name = "", .keys = KEY_B},
    {.name = "games-back-tapped", .x = 20, .y = 12},
    {.name = "", .keys = KEY_START},
    {.name = "", .keys = KEY_DOWN},
    {.name = "games-add", .keys = KEY_Y},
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
    {.name = "standard-circle", .keys = KEY_CPAD_RIGHT, .circleX = 150}, // does nothing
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
    {.name = "", .x = 300, .y = 16},
    {.name = "filter-closed", .x = 20, .y = 12},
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

    {.name = "lobby", .keys = KEY_B},
    {.name = "", .keys = KEY_B},
    {.name = "lobby-tapped", .x = 240, .y = 198},
    {.name = "menu-after-lobby", .keys = KEY_B},
    {.name = "editor-load", .keys = KEY_X},
    {.name = "editor-empty", .x = 20, .y = 12},
    {.name = "editor-added", .keys = KEY_A},
    {.name = "", .keys = KEY_DRIGHT},
    {.name = "", .keys = KEY_A},
    {.name = "editor-added-more", .keys = KEY_A},
    {.name = "editor-dragging-in", .x = 224, .y = 200, .dragX = -205, .dragY = -135, .hold = true},
    {.name = "editor-dragged-in"},
    {.name = "editor-circle", .keys = KEY_CPAD_LEFT, .circleX = -150},
    {.name = "editor-removed", .keys = KEY_A},
    {.name = "editor-results", .keys = KEY_DDOWN},
    {.name = "editor-page-wrapped", .keys = KEY_L},
    {.name = "editor-unsaved", .keys = KEY_B},
    {.name = "", .keys = KEY_B}, // cancel
    {.name = "editor-menu", .keys = KEY_START},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_DOWN},
    {.name = "editor-save", .keys = KEY_A},
    {.name = "editor-save-closed", .x = 20, .y = 12},
    {.name = "", .keys = KEY_START},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_A},
    {.name = "editor-save-name", .keys = KEY_Y, .text = "My Deck: 1"},
    {.name = "editor-save-text", .keys = KEY_X, .text = "2 Ace of Spades\n1 King of Hearts\n1 Nobody"},
    {.name = "editor-save-renamed", .keys = KEY_Y, .text = "My Deck: 1"},
    {.name = "editor-saved-missing", .keys = KEY_A},
    {.name = "editor-saved", .keys = KEY_A},
    {.name = "editor-left", .x = 16, .y = 12}, // there are no changes now
    {.name = "editor-load-mine", .x = 80, .y = 166}, // Deck Editor
    {.name = "editor-write", .keys = KEY_START},
    {.name = "editor-write-text", .keys = KEY_X, .text = "2 Ace of Spades\n3 ace of spades <DARK_BACK>\n1 Nobody\n4x Joker"},
    {.name = "editor-write-overwrite", .keys = KEY_Y, .text = "My Deck_ 1"},
    {.name = "editor-write-asks", .keys = KEY_A},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_Y, .text = "Another"},
    {.name = "editor-missing", .keys = KEY_A},
    {.name = "", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_A}, // load
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_DOWN},
    {.name = "editor-load-built-in", .keys = KEY_DOWN},
    {.name = "editor-rows", .keys = KEY_A},
    {.name = "editor-dragging", .x = 14, .y = 45, .dragX = 80, .dragY = 60, .hold = true},
    {.name = "editor-dragged"},
    {.name = "editor-dragging-out", .x = 14, .y = 45, .dragX = 80, .dragY = 160, .hold = true},
    {.name = "editor-dragged-out"},
    {.name = "editor-scrolled", .x = 314, .y = 40, .dragY = 80},
    {.name = "", .keys = KEY_START},
    {.name = "editor-columns", .x = 160, .y = 155},
    {.name = "editor-columns-right", .keys = KEY_DRIGHT},
    {.name = "editor-columns-up", .keys = KEY_DUP},
    {.name = "editor-columns-dragging", .x = 100, .y = 60, .dragX = 60, .dragY = 20, .hold = true},
    {.name = "editor-columns-dragged"},
    {.name = "editor-searched", .keys = KEY_Y, .text = "king"},
    {.name = "editor-filter", .keys = KEY_X},
    {.name = "", .keys = KEY_B},
    {.name = "editor-menu-tapped", .x = 290, .y = 12},
    {.name = "", .x = 160, .y = 87}, // load
    {.name = "", .keys = KEY_X}, // do not save
    {.name = "editor-delete", .keys = KEY_X},
    {.name = "editor-deleted", .keys = KEY_A},
    {.name = "editor-edit", .keys = KEY_Y},
    {.name = "editor-clear", .keys = KEY_R},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 160, .y = 155}, // rows
    {.name = "editor-unsaved-again", .keys = KEY_B},
    {.name = "menu-after-editor", .x = 160, .y = 140}, // do not save

    {.name = "table-asks", .x = 240, .y = 166}, // Single-player
    {.name = "table-loaded", .keys = KEY_A},
    {.name = "table-dealt", .keys = KEY_A},
    {.name = "table-drew", .keys = KEY_A},
    {.name = "table-dragging", .x = 26, .y = 55, .dragX = 100, .dragY = 30, .hold = true},
    {.name = "table-dragged"}, // the touch ends
    {.name = "table-flipped", .keys = KEY_Y},
    {.name = "table-hand-to-table", .x = 160, .y = 212, .dragX = 30, .dragY = -118},
    {.name = "table-rotated", .keys = KEY_R},
    {.name = "table-to-hand", .x = 126, .y = 85, .dragX = 100, .dragY = 125},
    {.name = "table-card-moved", .x = 26, .y = 55, .dragX = 200, .dragY = 60},
    {.name = "table-card-steered", .circleY = -150}, // is still selected
    {.name = "", .keys = KEY_B},
    {.name = "table-panned", .circleY = 150},
    {.name = "table-menu", .keys = KEY_START},
    {.name = "table-left", .x = 230, .y = 42},
    {.name = "table-continued", .x = 160, .y = 80},
    {.name = "", .keys = KEY_START},
    {.name = "table-decks", .x = 230, .y = 71},
    {.name = "table-my-deck", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 230, .y = 42},
    {.name = "", .keys = KEY_LEFT},
    {.name = "", .keys = KEY_A},
    {.name = "table-mahjong", .keys = KEY_A},
    {.name = "table-mahjong-dealt", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 230, .y = 42},
    {.name = "", .keys = KEY_LEFT},
    {.name = "", .keys = KEY_A},
    {.name = "table-dominoes", .keys = KEY_A},
    {.name = "", .keys = KEY_A},
    {.name = "table-dominoes-played", .x = 160, .y = 212, .dragY = -120},
    {.name = "table-dominoes-stats", .keys = KEY_SELECT},
    {.name = "", .keys = KEY_SELECT},
    {.name = "table-dominoes-search", .keys = KEY_START},
    {.name = "", .x = 90, .y = 100},
    {.name = "", .keys = KEY_X},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "", .x = 160, .y = 190, .dragY = -180},
    {.name = "filter-russian", .x = 162, .y = 163},
    {.name = "table-search-russian", .keys = KEY_Y},
    {.name = "table-russian", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "table-russian-decks", .x = 230, .y = 71},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_START},
    {.name = "menu-russian", .x = 230, .y = 42},
    {.name = "", .keys = KEY_X},
    {.name = "editor-dominoes", .keys = KEY_A},
    {.name = "editor-dominoes-russian", .keys = KEY_A},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_X},
    {.name = "", .keys = KEY_RIGHT},
    {.name = "", .keys = KEY_X},
    {.name = "editor-mahjong", .keys = KEY_A},
};

#else

// Only the game in tests/table-game, which has all that a game can have on the table.
static const Step s_script[] = {
    {.name = "menu"},
    {.name = "asks-decks", .keys = KEY_A},
    {.name = "asks-play", .keys = KEY_A},
    {.name = "asks-hand", .keys = KEY_A},
    {.name = "deal-more", .keys = KEY_UP},
    {.name = "dealt", .x = 220, .y = 158},
    {.name = "deselected", .x = 180, .y = 100}, // between everything
    {.name = "points", .x = 146, .y = 10, .text = "33"},
    {.name = "points-more", .x = 200, .y = 10},
    {.name = "zoomed-out", .keys = 0, .circleY = -150, .l = true},
    {.name = "hand-dragging-to-zone", .x = 140, .y = 212, .dragX = 30, .dragY = -144, .hold = true},
    {.name = "hand-to-zone"},
    {.name = "hand-to-zone-2", .x = 160, .y = 212, .dragX = -20, .dragY = -144},
    {.name = "hand-actions", .x = 139, .y = 212},
    {.name = "hand-move", .keys = KEY_A},
    {.name = "hand-played", .keys = KEY_A}, // to the table
    {.name = "zone-selected", .x = 185, .y = 68},
    {.name = "tapped", .x = 182, .y = 10}, // the button
    {.name = "tapped-deselected", .keys = KEY_B},
    {.name = "table-menu-start", .keys = KEY_START},
    {.name = "die", .x = 90, .y = 129},
    {.name = "die-sides", .keys = KEY_ZL, .text = "8"},
    {.name = "die-value", .keys = KEY_ZR, .text = "8"},
    {.name = "die-more", .keys = KEY_R}, // starts again at 1
    {.name = "die-less", .keys = KEY_L},
    {.name = "die-sides-button", .x = 103, .y = 10, .text = "6"},
    {.name = "die-value-button", .x = 182, .y = 10, .text = "5"},
    {.name = "die-colors", .keys = KEY_Y},
    {.name = "", .keys = KEY_DOWN},
    {.name = "die-red", .keys = KEY_A},
    {.name = "die-steered", .circleX = 40},
    {.name = "die-steered-back", .circleX = -40},
    {.name = "die-in-zone", .x = 160, .y = 95, .dragX = -57, .dragY = 1},
    {.name = "zone-asks", .x = 103, .y = 77},
    {.name = "zone-rolled", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "counter", .x = 230, .y = 129},
    {.name = "counter-more", .keys = KEY_R},
    {.name = "counter-moved", .x = 160, .y = 95, .dragX = 40, .dragY = 20},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 230, .y = 129},
    {.name = "counter-merged", .x = 160, .y = 95, .dragX = 42, .dragY = 20},
    {.name = "shaken", .shake = true},
    {.name = "", .x = 180, .y = 150},
    {.name = "turned", .circleX = 150, .l = true},
    {.name = "", .keys = KEY_START},
    {.name = "view-reset", .x = 90, .y = 187},
    {.name = "stack-selected", .x = 102, .y = 135},
    {.name = "stack-held", .x = 102, .y = 135, .hold = true},
    {.name = "stack-list", .keys = KEY_X},
    {.name = "", .keys = KEY_DOWN},
    {.name = "stack-viewed", .keys = KEY_A},
    {.name = "viewer-scrolled", .x = 250, .y = 60, .dragX = -200},
    {.name = "viewer-dragging", .x = 100, .y = 60, .dragX = 30, .dragY = 60, .hold = true},
    {.name = "viewer-taken-out"},
    {.name = "viewer-put-back", .x = 130, .y = 120, .dragX = -10, .dragY = -60},
    {.name = "viewer-move", .keys = KEY_A},
    {.name = "", .keys = KEY_B},
    {.name = "viewer-closed", .keys = KEY_B},
    {.name = "table-menu", .keys = KEY_START},
    {.name = "settings", .x = 230, .y = 187},
    {.name = "", .keys = KEY_A},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_A},
    {.name = "", .keys = KEY_DOWN},
    {.name = "", .keys = KEY_A},
    {.name = "settings-changed", .keys = KEY_UP},
    {.name = "settings-applied", .keys = KEY_B},
    {.name = "help", .keys = KEY_START},
    {.name = "help-shown", .x = 90, .y = 216},
    {.name = "", .keys = KEY_B},
    {.name = "hand-added", .x = 88, .y = 172}, // the tab
    {.name = "hand-moved-to", .keys = KEY_ZL},
    {.name = "hand-to-tab", .x = 160, .y = 212, .dragX = -103, .dragY = -40},
    {.name = "drawn", .x = 300, .y = 172},
    {.name = "hand-to-deck", .x = 160, .y = 212, .dragX = 0, .dragY = -40},
    {.name = "hand-2", .x = 56, .y = 172},
    {.name = "", .keys = KEY_START},
    {.name = "hand-remove-asks", .x = 230, .y = 158},
    {.name = "hand-removed", .keys = KEY_A},
    {.name = "", .x = 300, .y = 172}, // so that no hand is dealt later
    {.name = "hand-hidden", .x = 30, .y = 172},
    {.name = "hand-shown", .x = 30, .y = 230},
    {.name = "", .keys = KEY_START},
    {.name = "search", .x = 90, .y = 100},
    {.name = "", .keys = KEY_Y, .text = "leader"},
    {.name = "search-taken", .keys = KEY_START},
    {.name = "", .keys = KEY_X},
    {.name = "", .keys = KEY_UP},
    {.name = "stack-list-end", .keys = KEY_LEFT},
    {.name = "stack-save", .keys = KEY_A},
    {.name = "stack-saved", .keys = KEY_A},
    {.name = "", .keys = KEY_X},
    {.name = "", .keys = KEY_UP},
    {.name = "stack-delete-asks", .keys = KEY_A},
    {.name = "stack-deleted", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 230, .y = 71},
    {.name = "", .keys = KEY_DOWN},
    {.name = "second-deck", .keys = KEY_A},
    {.name = "second-deck-played", .keys = KEY_A},
    {.name = "deck-list", .x = 160, .y = 172},
    {.name = "", .keys = KEY_UP},
    {.name = "deck-chosen", .keys = KEY_A},
    {.name = "deck-drawn", .x = 300, .y = 172},
    {.name = "", .keys = KEY_START},
    {.name = "left", .x = 230, .y = 42},
    {.name = "continued", .keys = KEY_A},
    {.name = "", .keys = KEY_START},
    {.name = "restart-asks", .x = 230, .y = 216},
    {.name = "restarted", .keys = KEY_A}, // without asking for the deck, as set
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_B},
    {.name = "restarted-selected", .x = 102, .y = 135},
    {.name = "stack-steered", .circleX = 50, .circleY = 50},
    {.name = "stack-steered-to-edge", .circleX = 150, .circleY = 150},
    {.name = "stack-steered-along-edge", .circleX = -150}, // the view stays
    {.name = "stack-turned", .circleX = 75, .l = true},
    {.name = "stack-turned-straight", .circleX = 90, .r = true},
    {.name = "stack-turned-back", .circleX = -169, .l = true},
    {.name = "stack-hand-hidden", .keys = KEY_ZL}, // the stack stays selected
    {.name = "stack-hand-shown", .keys = KEY_ZL},
    {.name = "", .keys = KEY_B},
    {.name = "buttons-draw-x", .keys = KEY_B},
    {.name = "", .keys = KEY_R},
    {.name = "buttons-draw-x-more", .keys = KEY_R},
    {.name = "buttons-draw-x-less", .keys = KEY_L},
    {.name = "", .keys = KEY_B},
    {.name = "buttons-draw-1", .keys = KEY_A},
    {.name = "buttons-point-more", .keys = KEY_R},
    {.name = "buttons-zoomed", .keys = KEY_L, .circleY = 60, .l = true}, // takes no point
    {.name = "buttons-zoomed-back", .keys = KEY_R, .circleY = -60, .r = true}, // adds no point
    {.name = "", .keys = KEY_L},
    {.name = "buttons-points-less", .keys = KEY_L},
    {.name = "buttons-hand-hidden", .keys = KEY_ZL},
    {.name = "buttons-hand-added", .keys = KEY_ZR},
    {.name = "buttons-hand-1", .keys = KEY_ZL},
    {.name = "buttons-hand-2", .keys = KEY_ZR},
    {.name = "buttons-cards", .keys = KEY_Y},
    {.name = "", .keys = KEY_B},
    {.name = "buttons-decks", .keys = KEY_X},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 230, .y = 129},
    {.name = "item-counter-value", .keys = KEY_A, .text = "-120"},
    {.name = "item-counter-less", .keys = KEY_L},
    {.name = "item-counter-turned", .circleX = -60, .circleY = 100, .l = true}, // takes nothing
    {.name = "item-counter-value-button", .x = 127, .y = 10, .text = "9999"},
    {.name = "item-counter-colors", .keys = KEY_Y},
    {.name = "", .keys = KEY_B},
    {.name = "item-counter-deleted", .keys = KEY_X}, // and the points are as before
    {.name = "", .keys = KEY_START},
    {.name = "", .x = 90, .y = 129},
    {.name = "item-die-rolled", .keys = KEY_A},
    {.name = "item-die-turned", .circleX = 60, .r = true},
    {.name = "", .keys = KEY_ZL, .text = "20"},
    {.name = "item-die-turned-more", .circleX = 109, .l = true}, // nearly straight, so it gets that
    {.name = "item-die-deleted", .keys = KEY_X},
    {.name = "", .keys = KEY_ZL},
    {.name = "hand-card-selected", .x = 160, .y = 212},
    {.name = "hand-card-flipped", .keys = KEY_Y},
    {.name = "", .keys = KEY_R}, // does nothing
    {.name = "", .keys = KEY_L}, // the same
    {.name = "hand-card-dragged", .x = 160, .y = 212, .dragX = 60}, // stays as it is
    {.name = "hand-card-not-turned", .circleX = 60, .l = true}, // nor the view
    {.name = "hand-card-front", .keys = KEY_Y},
    {.name = "hand-card-scrolled", .circleY = -60, .r = true}, // if its text is long
    {.name = "hand-card-delete-asks", .keys = KEY_X},
    {.name = "", .keys = KEY_B},
    {.name = "", .keys = KEY_Y},
    {.name = "", .keys = KEY_A},
    {.name = "hand-card-moved", .keys = KEY_A}, // face down
    {.name = "hand-card-hand-2", .keys = KEY_ZR},
    {.name = "", .keys = KEY_START},
    {.name = "item-help", .x = 90, .y = 216},
};

#endif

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
    if (step->l && s_stepFrame < 40)
        input->held |= KEY_L;
    if (step->r && s_stepFrame < 40)
        input->held |= KEY_R;
    if (s_stepFrame < 40)
        input->circle.dy = step->circleY, input->circle.dx = step->circleX;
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

bool inputLines(const char *hint, char *text, size_t size)
{
    return inputText(hint, text, size, false);
}

static bool s_shaking;

void inputEnableShaking(bool enable)
{
    s_shaking = enable;
}

bool inputShaken(void)
{
    return s_shaking && s_stepFrame == 0 && s_step < sizeof s_script / sizeof *s_script && s_script[s_step].shake;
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
    if (++s_stepFrame < 60 + s_script[s_step].wait || (imagesBusy() && s_stepFrame < 600))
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
