// SPDX-License-Identifier: MIT

#include "games.h"

#include "download.h"
#include "list.h"
#include "menu.h"
#include "ui.h"

#include <math.h>
#include <string.h>

#define BUTTONS_Y 210
#define VIEW_H (BUTTONS_Y - TITLE_H)
#define MARGIN 8
#define ROW_H 36
#define BUTTON_H 30

static struct {
    int focus;
    Scroll scroll;
    bool asking; // whether to delete the game
    bool adding; // the list of ways to add one is open
    List list;
    char url[DOWNLOAD_URL];
} s = {.url = "https://"};

enum { ADD_BROWSE, ADD_URL, ADD_FIND };

static void add(void)
{
    s.adding = true;
    s.scroll.touching = false;
    listStart(&s.list, "Add Games", 1);
    listAdd(&s.list, ADD_BROWSE, "Browse cgs.games");
    listAdd(&s.list, ADD_URL, "Enter the URL of a game");
    listAdd(&s.list, ADD_FIND, "Look for new packs on the SD card");
}

void gamesOpen(void)
{
    s.focus = menuSelected();
    s.scroll = (Scroll){0};
    s.asking = s.adding = false;
    if (menuCount() == 0)
        add();
    scrollShow(&s.scroll, s.focus * ROW_H, ROW_H + MARGIN, VIEW_H);
}

int gamesFocused(void)
{
    return s.focus;
}

void gamesFocus(int game)
{
    s.focus = game;
    scrollShow(&s.scroll, s.focus * ROW_H, ROW_H + MARGIN, VIEW_H);
}

const char *gamesUrl(void)
{
    return s.url;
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

// Only if it is known where the game came from.
static bool canUpdate(void)
{
    return s.focus < menuCount() && *menuUrl(s.focus);
}

static GamesResult updateAdding(const Input *input)
{
    int chosen = listUpdate(&s.list, input);
    s.adding = chosen == LIST_OPEN;
    switch (chosen) {
    case ADD_BROWSE: return GAMES_BROWSE;
    case ADD_URL:
        return inputText("URL of a cgs.json, or of a page on cgs.games", s.url, sizeof s.url, false) && *s.url
                   ? GAMES_DOWNLOAD
                   : GAMES_OPEN;
    case ADD_FIND:
        menuFindGames();
        gamesOpen();
        s.adding = false;
        break;
    }
    return GAMES_OPEN;
}

static GamesResult tap(int x, int y)
{
    if (y < TITLE_H) {
        if (x < TITLE_BUTTON_W)
            return GAMES_CLOSED;
        return x >= BOTTOM_W - TITLE_BUTTON_W && menuCount() > 0 ? ask() : GAMES_OPEN;
    }
    int button = y >= BUTTONS_Y ? x * 3 / BOTTOM_W : -1;
    if (button == 0)
        add();
    if (button == 0 || menuCount() == 0)
        return GAMES_OPEN;
    if (button == 1)
        return canUpdate() ? GAMES_UPDATE : GAMES_OPEN;
    if (button == 2)
        return GAMES_SELECT;
    int row = floorf((y - TITLE_H - MARGIN / 2 + s.scroll.position) / ROW_H);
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
    if (s.adding)
        return updateAdding(input);
    if (input->down & (KEY_B | KEY_START))
        return GAMES_CLOSED;
    if (input->down & KEY_Y) {
        add();
        return GAMES_OPEN;
    }
    if (count > 0) {
        if (input->down & KEY_A)
            return GAMES_SELECT;
        if (input->down & KEY_R)
            return ask();
        if ((input->down & KEY_X) && canUpdate())
            return GAMES_UPDATE;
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
    drawTextCentered("Y: add games   X: update   R: delete   B: back", TOP_W / 2, 227, 0.45f, CLR_GOLD_DARK);
}

void gamesDrawBottom(void)
{
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    int count = menuCount();
    if (count == 0)
        drawTextCentered("No games found", BOTTOM_W / 2, 110, 0.55f, CLR_TEXT);
    for (int i = 0; i < count; i++) {
        float y = floorf(TITLE_H + MARGIN + i * ROW_H - s.scroll.position);
        if (y >= BUTTONS_Y || y + BUTTON_H <= TITLE_H)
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
        C2D_DrawRectSolid(BOTTOM_W - 3, TITLE_H + (VIEW_H - bar) * s.scroll.position / hidden, 0.5f, 3, bar,
                          CLR_MAROON);
    }

    drawTitleBar("Games Management");
    if (count > 0)
        drawTitleDelete();
    C2D_DrawRectSolid(0, BUTTONS_Y, 0.5f, BOTTOM_W, SCREEN_H - BUTTONS_Y, CLR_PANEL);
    static const char *const buttons[] = {"Y: Add", "X: Update", "A: Select"};
    for (int i = 0; i < (count > 0 ? 3 : 1); i++) {
        float x = i * 107 + 1, y = BUTTONS_Y + 2, height = SCREEN_H - BUTTONS_Y - 4;
        if (i == 1 && !canUpdate())
            drawDisabledButton(buttons[i], x, y, 104, height);
        else
            drawButton(buttons[i], x, y, 104, height, false);
    }
    if (s.asking) {
        char text[GAME_TEXT + 16];
        snprintf(text, sizeof text, "Delete %s?", menuName(s.focus));
        drawQuestion(text, "Its table and your decks are deleted too.");
    }
    if (s.adding)
        listDraw(&s.list);
}
