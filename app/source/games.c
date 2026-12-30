// SPDX-License-Identifier: MIT

#include "games.h"

#include "menu.h"
#include "ui.h"

#include <math.h>
#include <string.h>

#define HEADER_H 26
#define BUTTONS_Y 210
#define VIEW_H (BUTTONS_Y - HEADER_H)
#define MARGIN 8
#define ROW_H 36
#define BUTTON_H 30

static struct {
    int focus;
    Scroll scroll;
    bool asking; // whether to delete the game
} s;

void gamesOpen(void)
{
    s.focus = menuSelected();
    s.scroll = (Scroll){0};
    s.asking = false;
    scrollShow(&s.scroll, s.focus * ROW_H, ROW_H + MARGIN, VIEW_H);
}

int gamesFocused(void)
{
    return s.focus;
}

static float hiddenHeight(void)
{
    return fmaxf(0, menuCount() * ROW_H + MARGIN - VIEW_H);
}

// --- Input ---

static GamesResult ask(void)
{
    s.asking = true;
    s.scroll.touching = false;
    return GAMES_OPEN;
}

static GamesResult tap(int x, int y)
{
    if (y < HEADER_H)
        return x >= BOTTOM_W - 40 ? GAMES_CLOSED : GAMES_OPEN;
    if (menuCount() == 0)
        return GAMES_OPEN;
    if (y >= BUTTONS_Y)
        return x < BOTTOM_W / 2 ? ask() : GAMES_SELECT;
    int row = floorf((y - HEADER_H - MARGIN / 2 + s.scroll.position) / ROW_H);
    if (row < 0 || row >= menuCount())
        return GAMES_OPEN;
    if (row == s.focus)
        return GAMES_SELECT;
    s.focus = row;
    return GAMES_OPEN;
}

GamesResult gamesUpdate(const Input *input)
{
    int count = menuCount();
    if (s.focus >= count) // the last one was deleted
        s.focus = count > 0 ? count - 1 : 0;
    if (s.asking) {
        Answer answer = questionUpdate(input);
        s.asking = answer == ANSWER_NONE;
        return answer == ANSWER_YES ? GAMES_DELETE : GAMES_OPEN;
    }
    if (input->down & (KEY_B | KEY_START))
        return GAMES_CLOSED;
    if (count > 0) {
        if (input->down & KEY_A)
            return GAMES_SELECT;
        if (input->down & KEY_X)
            return ask();
        int before = s.focus;
        if (input->repeat & KEY_DOWN)
            s.focus = (s.focus + 1) % count;
        else if (input->repeat & KEY_UP)
            s.focus = (s.focus + count - 1) % count;
        if (s.focus != before)
            scrollShow(&s.scroll, s.focus * ROW_H, ROW_H + MARGIN, VIEW_H);
    }
    if (scrollTouch(&s.scroll, input, hiddenHeight()))
        return tap(s.scroll.startX, s.scroll.startY);
    return GAMES_OPEN;
}

// --- Drawing ---

void gamesDrawTop(void)
{
    drawBackground(TOP_W, 0, SCREEN_H);
    if (s.focus < menuCount())
        menuDrawCover(s.focus);
    C2D_DrawRectSolid(0, 214, 0.5f, TOP_W, SCREEN_H - 214, CLR_PANEL);
    drawTextCentered("To add games, send packs with CGS Receiver.", TOP_W / 2, 227, 0.45f, CLR_GOLD_DARK);
}

void gamesDrawBottom(void)
{
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    int count = menuCount();
    if (count == 0)
        drawTextCentered("No games found", BOTTOM_W / 2, 110, 0.55f, CLR_TEXT);
    for (int i = 0; i < count; i++) {
        float y = floorf(HEADER_H + MARGIN + i * ROW_H - s.scroll.position);
        if (y >= BUTTONS_Y || y + BUTTON_H <= HEADER_H)
            continue;
        bool current = i == menuSelected();
        drawButton("", MARGIN, y, BOTTOM_W - 2 * MARGIN, BUTTON_H, i == s.focus);
        if (current)
            C2D_DrawRectSolid(MARGIN + 6, y + 6, 0.5f, 4, BUTTON_H - 12, CLR_GOLD);
        drawTextFit(menuName(i), MARGIN + 18, y + BUTTON_H / 2, 0.55f, current ? CLR_GOLD : CLR_TEXT,
                    BOTTOM_W - 2 * MARGIN - 28);
    }
    float hidden = hiddenHeight();
    if (hidden > 0) {
        float bar = VIEW_H * VIEW_H / (hidden + VIEW_H);
        C2D_DrawRectSolid(BOTTOM_W - 3, HEADER_H + (VIEW_H - bar) * s.scroll.position / hidden, 0.5f, 3, bar,
                          CLR_MAROON);
    }

    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, HEADER_H, CLR_PANEL);
    C2D_DrawRectSolid(0, HEADER_H - 1, 0.5f, BOTTOM_W, 1, CLR_GOLD_DARK);
    drawTextCentered("Games Management", BOTTOM_W / 2, HEADER_H / 2, 0.55f, CLR_GOLD);
    drawButton("B", BOTTOM_W - 34, 2, 32, HEADER_H - 5, false);
    C2D_DrawRectSolid(0, BUTTONS_Y, 0.5f, BOTTOM_W, SCREEN_H - BUTTONS_Y, CLR_PANEL);
    if (count > 0) {
        float height = SCREEN_H - BUTTONS_Y - 4;
        drawButton("X: Delete", 2, BUTTONS_Y + 2, BOTTOM_W / 2 - 3, height, false);
        drawButton("A: Select", BOTTOM_W / 2 + 1, BUTTONS_Y + 2, BOTTOM_W / 2 - 3, height, false);
    }
    if (s.asking) {
        char text[GAME_TEXT + 16];
        snprintf(text, sizeof text, "Delete %s?", menuName(s.focus));
        drawQuestion(text, "Its saved table is deleted too.");
    }
}
