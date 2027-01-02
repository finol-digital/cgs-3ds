// SPDX-License-Identifier: MIT

#include "explorer.h"

#include "cardview.h"
#include "filter.h"
#include "finder.h"
#include "images.h"
#include "ui.h"

#include <math.h>
#include <stdlib.h>

#define COLUMNS 5
#define COLUMN_W (BOTTOM_W / COLUMNS)
#define CARD_W 56 // cards fit this
#define CARD_H 78
#define GAP 8
#define HEADER_H 32
#define FOOTER_Y 216
#define VIEW_H (FOOTER_Y - HEADER_H)
#define BACK_W 44
#define FILTER_X (BOTTOM_W - 2 - FINDER_FUNNEL_W)
#define PAGE_X 70 // the page buttons reach this far to the sides of the middle
#define GAMES_W 78 // the button at the left of the footer

static struct {
    Game *game;
    Finder finder;
    CardView view;
    int selected; // the page is that of the selected card
    Scroll touch; // only tells taps from drags, as pages do not scroll
    float cardW, cardH;
    bool picking, pickedAll;
} s;

static void showFirst(void)
{
    s.selected = 0;
    s.touch = (Scroll){0};
    s.view = (CardView){0};
}

static const char *openFor(Game *game, bool picking)
{
    s.game = game;
    s.picking = picking;
    if (!finderOpen(&s.finder, game))
        return "Not enough memory";
    float scale = fminf(CARD_W / game->cardWidth, CARD_H / game->cardHeight);
    s.cardW = roundf(game->cardWidth * scale);
    s.cardH = roundf(game->cardHeight * scale);
    showFirst();
    return NULL;
}

const char *explorerOpen(Game *game)
{
    return openFor(game, false);
}

const char *explorerOpenToPick(Game *game)
{
    return openFor(game, true);
}

void explorerClose(void)
{
    finderClose(&s.finder);
}

int explorerPicked(const u32 **cards, const char **query)
{
    *cards = s.finder.cards + (s.pickedAll ? 0 : s.selected);
    *query = s.finder.query;
    return s.pickedAll ? s.finder.count : 1;
}

static ExplorerResult pick(bool all)
{
    s.pickedAll = all;
    s.touch.touching = false;
    return s.finder.count > 0 ? EXPLORER_PICKED : EXPLORER_OPEN;
}

// --- Cards ---

static void selectCard(int index)
{
    if (index >= 0 && index < s.finder.count)
        s.selected = index;
}

static float rowHeight(void)
{
    return s.cardH + GAP;
}

// --- Pages ---

static int pageRows(void)
{
    int rows = (VIEW_H - GAP) / rowHeight();
    return rows > 0 ? rows : 1;
}

static int pageSize(void)
{
    return pageRows() * COLUMNS;
}

static int pageCount(void)
{
    int pages = (s.finder.count + pageSize() - 1) / pageSize();
    return pages > 0 ? pages : 1;
}

static int currentPage(void)
{
    return s.selected / pageSize();
}

// The top of the first row. The rows are in the middle of the screen.
static float pageTop(void)
{
    return HEADER_H + floorf((VIEW_H - (pageRows() * rowHeight() - GAP)) / 2);
}

// Goes round, as in CGS.
static void turnPage(int direction)
{
    selectCard((currentPage() + direction + pageCount()) % pageCount() * pageSize());
}

// --- Input ---

static ExplorerResult tap(int x, int y)
{
    if (y < HEADER_H) {
        if (x < BACK_W)
            return EXPLORER_CLOSED;
        if (x >= FILTER_X)
            finderFilter(&s.finder);
        else if (finderType(&s.finder))
            showFirst();
    } else if (y >= FOOTER_Y) {
        if (x < GAMES_W)
            return s.picking ? pick(true) : EXPLORER_GAMES;
        if (abs(x - BOTTOM_W / 2) <= PAGE_X)
            turnPage(x < BOTTOM_W / 2 ? -1 : 1);
    } else {
        int row = (y - pageTop() + GAP / 2) / rowHeight();
        if (row < pageRows())
            selectCard(currentPage() * pageSize() + row * COLUMNS + x / COLUMN_W);
    }
    return EXPLORER_OPEN;
}

ExplorerResult explorerUpdate(const Input *input)
{
    if (s.finder.filtering) {
        if (finderUpdate(&s.finder, input))
            showFirst();
        return EXPLORER_OPEN;
    }

    if (input->down & KEY_B)
        return EXPLORER_CLOSED;
    if (input->down & KEY_Y) {
        if (finderType(&s.finder))
            showFirst();
        return EXPLORER_OPEN;
    }
    if (input->down & KEY_X) {
        finderFilter(&s.finder);
        return EXPLORER_OPEN;
    }
    if (input->down & KEY_START) {
        s.touch.touching = false;
        return s.picking ? pick(true) : EXPLORER_GAMES;
    }
    if (input->repeat & KEY_DRIGHT)
        selectCard(s.selected + 1);
    if (input->repeat & KEY_DLEFT)
        selectCard(s.selected - 1);
    if (input->repeat & KEY_DDOWN) {
        int last = s.finder.count - 1; // the last row may be shorter
        if (s.selected / COLUMNS < last / COLUMNS)
            selectCard(s.selected + COLUMNS < last ? s.selected + COLUMNS : last);
    }
    if (input->repeat & KEY_DUP)
        selectCard(s.selected - COLUMNS);
    if (input->repeat & KEY_R)
        turnPage(1);
    else if (input->repeat & KEY_L)
        turnPage(-1);

    if (s.finder.count > 0) {
        cardViewShow(&s.view, s.game, s.finder.cards[s.selected]);
        if (s.picking && (input->down & KEY_A))
            return pick(false);
        if (input->down & KEY_A)
            cardViewFlip(&s.view);
        cardViewUpdate(&s.view, input);
    }

    if (scrollTouch(&s.touch, input, 0))
        return tap(s.touch.startX, s.touch.startY);
    return EXPLORER_OPEN;
}

// --- Top screen ---

void explorerDrawTop(void)
{
    if (s.finder.filtering) {
        filterDrawTop();
        return;
    }
    drawBackground(TOP_W, 0, SCREEN_H);
    if (s.finder.count == 0) {
        drawText("No cards found", 20, 20, 0.7f, CLR_GOLD, 0);
        drawText(s.picking ? "Y: search   X: filter   B: back to the table"
                           : "Y: search   X: filter   START: games   B: main menu",
                 20, 212, 0.5f, CLR_GOLD_DARK, 0);
        return;
    }
    cardViewShow(&s.view, s.game, s.finder.cards[s.selected]);
    cardViewDraw(&s.view, s.picking ? "A: take this card   START: take all\nY: search   X: filter   B: back"
                                    : "A: flip   Circle Pad: scroll\nY: search   X: filter   START: games");
}

// --- Bottom screen ---

static void drawHeader(void)
{
    drawBackground(BOTTOM_W, 0, HEADER_H);
    drawBackButton(2, 3, BACK_W - 6, HEADER_H - 6);
    finderDrawBar(&s.finder, BACK_W, 3, BOTTOM_W - 2 - BACK_W, HEADER_H - 6);
}

static void drawFooter(void)
{
    C2D_DrawRectSolid(0, FOOTER_Y, 0.5f, BOTTOM_W, SCREEN_H - FOOTER_Y, CLR_GOLD_DARK);
    C2D_DrawRectangle(0, FOOTER_Y + 2, 0.5f, BOTTOM_W, SCREEN_H - FOOTER_Y - 2, CLR_MAROON_DARK, CLR_MAROON_DARK,
                      CLR_PANEL, CLR_PANEL);
    float y = (FOOTER_Y + 2 + SCREEN_H) / 2, middle = BOTTOM_W / 2;
    drawButton(s.picking ? "Take all" : "Games", 2, FOOTER_Y + 4, GAMES_W - 4, SCREEN_H - FOOTER_Y - 6, false);
    char text[48];
    snprintf(text, sizeof text, "%d / %d", currentPage() + 1, pageCount());
    drawTextCentered(text, middle, y, fminf(0.5f, 70 / textWidth(text, 1)), CLR_TEXT); // between the arrows
    C2D_DrawTriangle(middle - 48, y, CLR_TEXT, middle - 40, y - 6, CLR_TEXT, middle - 40, y + 6, CLR_TEXT, 0.5f);
    C2D_DrawTriangle(middle + 48, y, CLR_TEXT, middle + 40, y - 6, CLR_TEXT, middle + 40, y + 6, CLR_TEXT, 0.5f);
    drawTextCentered("L", middle - 64, y, 0.42f, CLR_GOLD_DARK);
    drawTextCentered("R", middle + 64, y, 0.42f, CLR_GOLD_DARK);
    snprintf(text, sizeof text, "%d card%s", s.finder.count, s.finder.count == 1 ? "" : "s");
    drawTextRight(text, BOTTOM_W - 6, y, 0.42f, CLR_GOLD_DARK);
}

void explorerDrawBottom(void)
{
    if (s.finder.filtering) {
        filterDrawBottom();
        return;
    }
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    const Pack *pack = &s.game->pack;
    int size = pageSize(), first = currentPage() * size;
    for (int i = first; i < first + size && i < s.finder.count; i++) {
        float x = i % COLUMNS * COLUMN_W + floorf((COLUMN_W - s.cardW) / 2);
        float y = floorf(pageTop() + (i - first) / COLUMNS * rowHeight());
        if (i == s.selected)
            C2D_DrawRectSolid(x - 3, y - 3, 0.5f, s.cardW + 6, s.cardH + 6, CLR_SELECTED);
        if (!drawImage(pack->cards[s.finder.cards[i]].image, IMAGE_THUMB, x, y, s.cardW, s.cardH))
            C2D_DrawRectSolid(x, y, 0.5f, s.cardW, s.cardH, CLR_MAROON_DARK);
    }

    // Load the next and previous pages ahead, also those round the ends.
    C2D_Image ignored;
    for (int side = 1; side >= -1; side -= 2) {
        int other = (currentPage() + side + pageCount()) % pageCount() * size;
        for (int i = other; i < other + size && i < s.finder.count; i++)
            imageGet(pack->cards[s.finder.cards[i]].image, IMAGE_THUMB, &ignored);
    }

    drawHeader();
    drawFooter();
}
