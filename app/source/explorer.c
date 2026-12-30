// SPDX-License-Identifier: MIT

#include "explorer.h"

#include "filter.h"
#include "images.h"
#include "search.h"
#include "settings.h"
#include "ui.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define COLUMNS 5
#define COLUMN_W (BOTTOM_W / COLUMNS)
#define CARD_W 56 // cards fit this
#define CARD_H 78
#define GAP 8
#define HEADER_H 32
#define FOOTER_Y 216
#define VIEW_H (FOOTER_Y - HEADER_H)
#define BACK_W 44
#define FILTER_X 284
#define PAGE_X 70 // the page buttons reach this far to the sides of the middle
#define HINTS_Y 204
#define GAMES_W 78 // the button at the left of the footer

static struct {
    Game *game;
    Search search;
    Filters filters;
    char query[SEARCH_QUERY]; // in the search bar
    u32 *shown;
    int shownCount, selected; // the page is that of the selected card
    Scroll touch;             // only tells taps from drags, as pages do not scroll
    float cardW, cardH;
    int side; // 0 is the front, n the nth card of the group's back
    float textY, textHidden; // how far the details are scrolled, and can be
    bool filtering;
} s;

static void resetCard(void)
{
    s.side = 0;
    s.textY = 0;
}

static void find(void)
{
    filtersFormat(&s.filters, s.query, sizeof s.query);
    s.shownCount = searchCards(&s.search, &s.filters, g_settings.hideReprints, s.shown);
    s.selected = 0;
    s.touch = (Scroll){0};
    resetCard();
}

const char *explorerOpen(Game *game)
{
    s.game = game;
    s.shown = malloc((game->pack.cardCount + 1) * sizeof *s.shown);
    if (!s.shown || !searchOpen(&s.search, game)) {
        explorerClose();
        return "Not enough memory";
    }
    float scale = fminf(CARD_W / game->cardWidth, CARD_H / game->cardHeight);
    s.cardW = roundf(game->cardWidth * scale);
    s.cardH = roundf(game->cardHeight * scale);
    s.filtering = false;
    memset(&s.filters, 0, sizeof s.filters);
    find();
    return NULL;
}

void explorerClose(void)
{
    searchClose(&s.search);
    free(s.shown);
    s.shown = NULL;
}

// --- Cards ---

static const PackCard *selectedCard(void)
{
    return s.shownCount ? &s.game->pack.cards[s.shown[s.selected]] : NULL;
}

// The image on the current side of the selected card, and the id of its back if it is a named one.
static u32 sideImage(const PackCard *card, const char **backName)
{
    *backName = NULL;
    if (s.side == 0)
        return card->image;
    const Pack *pack = &s.game->pack;
    int side = 0;
    for (u32 i = 0; i < pack->cardCount; i++) {
        const PackCard *other = &pack->cards[i];
        if (other->row != card->row || ++side != s.side)
            continue;
        if (other->back == PACK_NONE)
            return s.game->cardBack;
        *backName = packString(pack, pack->backs[other->back].id);
        return pack->backs[other->back].image;
    }
    return PACK_NONE;
}

static int sideCount(const PackCard *card)
{
    int count = 1;
    for (u32 i = 0; i < s.game->pack.cardCount; i++)
        count += s.game->pack.cards[i].row == card->row;
    return count;
}

static void selectCard(int index)
{
    if (index < 0 || index >= s.shownCount || index == s.selected)
        return;
    s.selected = index;
    resetCard();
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
    int pages = (s.shownCount + pageSize() - 1) / pageSize();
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

static void searchHint(char *out, size_t size)
{
    snprintf(out, size, "Search %s cards", s.game->name);
}

static void typeSearch(void)
{
    char hint[GAME_TEXT + 16];
    searchHint(hint, sizeof hint);
    if (inputText(hint, s.query, sizeof s.query, false)) {
        filtersParse(&s.filters, s.query);
        find();
    }
}

static void openFilters(void)
{
    s.filtering = true;
    filterOpen(s.game, &s.filters);
}

static ExplorerResult tap(int x, int y)
{
    if (y < HEADER_H) {
        if (x < BACK_W)
            return EXPLORER_CLOSED;
        if (x >= FILTER_X)
            openFilters();
        else
            typeSearch();
    } else if (y >= FOOTER_Y) {
        if (x < GAMES_W)
            return EXPLORER_GAMES;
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
    if (s.filtering) {
        FilterResult result = filterUpdate(input);
        s.filtering = result == FILTER_OPEN || result == FILTER_LANGUAGE;
        if (result == FILTER_LANGUAGE) {
            imagesSetSource(NULL, NULL); // it reads from the pack on another thread
            gameSetLanguage(s.game, settingsLanguage());
            imagesSetPack(&s.game->pack);
            filterLayout();
        }
        if (result != FILTER_OPEN)
            settingsSave();
        if (result == FILTER_SEARCH)
            find();
        return EXPLORER_OPEN;
    }

    if (input->down & KEY_B)
        return EXPLORER_CLOSED;
    if (input->down & KEY_Y) {
        typeSearch();
        return EXPLORER_OPEN;
    }
    if (input->down & KEY_X) {
        openFilters();
        return EXPLORER_OPEN;
    }
    if (input->down & KEY_START) {
        s.touch.touching = false;
        return EXPLORER_GAMES;
    }
    const PackCard *card = selectedCard();
    if ((input->down & KEY_A) && card)
        s.side = (s.side + 1) % sideCount(card);

    if (input->repeat & KEY_DRIGHT)
        selectCard(s.selected + 1);
    if (input->repeat & KEY_DLEFT)
        selectCard(s.selected - 1);
    if (input->repeat & KEY_DDOWN) {
        int last = s.shownCount - 1; // the last row may be shorter
        if (s.selected / COLUMNS < last / COLUMNS)
            selectCard(s.selected + COLUMNS < last ? s.selected + COLUMNS : last);
    }
    if (input->repeat & KEY_DUP)
        selectCard(s.selected - COLUMNS);
    if (input->repeat & KEY_R)
        turnPage(1);
    else if (input->repeat & KEY_L)
        turnPage(-1);

    // The Circle Pad scrolls the details.
    float stick = abs(input->circle.dy) > 20 ? input->circle.dy / 20.0f : 0;
    s.textY = fmaxf(0, fminf(s.textHidden, s.textY - stick));

    if (scrollTouch(&s.touch, input, 0))
        return tap(s.touch.startX, s.touch.startY);
    return EXPLORER_OPEN;
}

// --- Top screen ---

static float drawLine(const char *label, const char *value, float x, float y, float width)
{
    static char line[2048];
    snprintf(line, sizeof line, "%s: %s", label, value);
    return drawText(line, x, y, 0.48f, CLR_TEXT, width) + 1;
}

static void drawDetails(const PackCard *card, const char *backName, float x)
{
    const Game *game = s.game;
    const Pack *pack = &game->pack;
    float width = TOP_W - x - 8, start = floorf(6 - s.textY);
    C2D_DrawRectSolid(x - 6, 0, 0.5f, TOP_W - x + 6, SCREEN_H, CLR_PANEL);
    float y = drawText(packCardName(pack, card), x, start, 0.62f, CLR_GOLD, width) + 4;
    const char *set = packSetName(pack, card->set), *code = packString(pack, pack->sets[card->set].code);
    char setText[256];
    snprintf(setText, sizeof setText, strcmp(set, code) == 0 ? "%s" : "%s (%s)", set, code);
    y = drawLine("Set", setText, x, y, width);
    y = drawLine("Id", packString(pack, card->id), x, y, width);
    for (u32 i = 0; i < game->propertyCount; i++)
        if (game->properties[i].type != PROPERTY_OBJECT) // not in packs
            y = drawLine(game->properties[i].display, packPropertyText(pack, card, i), x, y, width);
    if (backName)
        y = drawLine("Back", backName, x, y, width);
    s.textHidden = fmaxf(0, y - start + 6 - HINTS_Y);

    C2D_DrawRectSolid(x - 6, HINTS_Y, 0.5f, TOP_W - x + 6, SCREEN_H - HINTS_Y, CLR_PANEL);
    if (s.textHidden > 0) {
        float bar = HINTS_Y * HINTS_Y / (HINTS_Y + s.textHidden);
        C2D_DrawRectSolid(TOP_W - 3, (HINTS_Y - bar) * s.textY / s.textHidden, 0.5f, 3, bar, CLR_GOLD_DARK);
    }
    C2D_DrawRectSolid(x, HINTS_Y, 0.5f, width, 1, CLR_GOLD_DARK);
    drawText("A: turn over   Y: search\nX: filter   START: games", x, HINTS_Y + 5, 0.42f, CLR_GOLD_DARK, 0);
}

void explorerDrawTop(void)
{
    if (s.filtering) {
        filterDrawTop();
        return;
    }
    drawBackground(TOP_W, 0, SCREEN_H);
    const PackCard *card = selectedCard();
    if (!card) {
        drawText("No cards found", 20, 20, 0.7f, CLR_GOLD, 0);
        drawText("Y: search   X: filter   START: games   B: main menu", 20, 212, 0.5f, CLR_GOLD_DARK, 0);
        return;
    }
    const char *backName;
    u32 image = sideImage(card, &backName);
    float scale = fminf(232 / s.game->cardWidth, 232 / s.game->cardHeight);
    float width = roundf(s.game->cardWidth * scale), height = roundf(s.game->cardHeight * scale);
    float y = floorf((SCREEN_H - height) / 2);
    if (!drawImage(image, IMAGE_ZOOM, 4, y, width, height) && !drawImage(image, IMAGE_THUMB, 4, y, width, height))
        C2D_DrawRectSolid(4, y, 0.5f, width, height, CLR_MAROON_DARK);
    drawDetails(card, backName, 4 + width + 12);
}

// --- Bottom screen ---

static void drawHeader(void)
{
    drawBackground(BOTTOM_W, 0, HEADER_H);
    drawButton("", 2, 3, BACK_W - 6, HEADER_H - 6, false);
    // An arrow to the left
    float x = 11, y = HEADER_H / 2;
    C2D_DrawTriangle(x, y, CLR_TEXT, x + 9, y - 7, CLR_TEXT, x + 9, y + 7, CLR_TEXT, 0.5f);
    C2D_DrawRectSolid(x + 8, y - 2, 0.5f, 11, 4, CLR_TEXT);

    C2D_DrawRectSolid(BACK_W, 3, 0.5f, BOTTOM_W - 2 - BACK_W, HEADER_H - 6, CLR_FIELD);
    char hint[GAME_TEXT + 16];
    searchHint(hint, sizeof hint);
    drawTextFit(s.query[0] ? s.query : hint, BACK_W + 6, y, 0.48f, s.query[0] ? CLR_FIELD_TEXT : CLR_PLACEHOLDER,
                FILTER_X - BACK_W - 12);

    C2D_DrawRectSolid(FILTER_X, 3, 0.5f, 1, HEADER_H - 6, CLR_PLACEHOLDER);
    // A funnel, in color while there are filters
    u32 color = s.query[0] ? CLR_MAROON : CLR_FIELD_TEXT;
    x = (FILTER_X + BOTTOM_W - 2) / 2;
    C2D_DrawTriangle(x - 8, y - 7, color, x + 8, y - 7, color, x, y + 3, color, 0.5f);
    C2D_DrawRectSolid(x - 2, y - 2, 0.5f, 4, 10, color);
}

static void drawFooter(void)
{
    C2D_DrawRectSolid(0, FOOTER_Y, 0.5f, BOTTOM_W, SCREEN_H - FOOTER_Y, CLR_GOLD_DARK);
    C2D_DrawRectangle(0, FOOTER_Y + 2, 0.5f, BOTTOM_W, SCREEN_H - FOOTER_Y - 2, CLR_MAROON_DARK, CLR_MAROON_DARK,
                      CLR_PANEL, CLR_PANEL);
    float y = (FOOTER_Y + 2 + SCREEN_H) / 2, middle = BOTTOM_W / 2;
    drawButton("Games", 2, FOOTER_Y + 4, GAMES_W - 4, SCREEN_H - FOOTER_Y - 6, false);
    char text[48];
    snprintf(text, sizeof text, "%d / %d", currentPage() + 1, pageCount());
    drawTextCentered(text, middle, y, fminf(0.5f, 70 / textWidth(text, 1)), CLR_TEXT); // between the arrows
    C2D_DrawTriangle(middle - 48, y, CLR_TEXT, middle - 40, y - 6, CLR_TEXT, middle - 40, y + 6, CLR_TEXT, 0.5f);
    C2D_DrawTriangle(middle + 48, y, CLR_TEXT, middle + 40, y - 6, CLR_TEXT, middle + 40, y + 6, CLR_TEXT, 0.5f);
    drawTextCentered("L", middle - 64, y, 0.42f, CLR_GOLD_DARK);
    drawTextCentered("R", middle + 64, y, 0.42f, CLR_GOLD_DARK);
    snprintf(text, sizeof text, "%d card%s", s.shownCount, s.shownCount == 1 ? "" : "s");
    drawTextRight(text, BOTTOM_W - 6, y, 0.42f, CLR_GOLD_DARK);
}

void explorerDrawBottom(void)
{
    if (s.filtering) {
        filterDrawBottom();
        return;
    }
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    const Pack *pack = &s.game->pack;
    int size = pageSize(), first = currentPage() * size;
    for (int i = first; i < first + size && i < s.shownCount; i++) {
        float x = i % COLUMNS * COLUMN_W + floorf((COLUMN_W - s.cardW) / 2);
        float y = floorf(pageTop() + (i - first) / COLUMNS * rowHeight());
        if (i == s.selected)
            C2D_DrawRectSolid(x - 3, y - 3, 0.5f, s.cardW + 6, s.cardH + 6, CLR_SELECTED);
        if (!drawImage(pack->cards[s.shown[i]].image, IMAGE_THUMB, x, y, s.cardW, s.cardH))
            C2D_DrawRectSolid(x, y, 0.5f, s.cardW, s.cardH, CLR_MAROON_DARK);
    }

    // Load the next and previous pages ahead, also those round the ends.
    C2D_Image ignored;
    for (int side = 1; side >= -1; side -= 2) {
        int other = (currentPage() + side + pageCount()) % pageCount() * size;
        for (int i = other; i < other + size && i < s.shownCount; i++)
            imageGet(pack->cards[s.shown[i]].image, IMAGE_THUMB, &ignored);
    }

    drawHeader();
    drawFooter();
}
