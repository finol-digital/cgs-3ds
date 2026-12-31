// SPDX-License-Identifier: MIT

#include "editor.h"

#include "cardview.h"
#include "deckload.h"
#include "decktext.h"
#include "filter.h"
#include "finder.h"
#include "ui.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BACK_W 34
#define BUTTON_W 40 // New, Load and Save, at the right of the title bar
#define BUTTONS_X (BOTTOM_W - 3 * BUTTON_W)
#define DECK_Y TITLE_H
#define DECK_H 114
#define DECK_BOTTOM (DECK_Y + DECK_H)
#define MARGIN 4
#define SCROLLBAR 12
#define DECK_CARD_SHORT 36 // cards of the deck fit this, upright or lying
#define DECK_CARD_LONG 50
#define BAR_Y (DECK_BOTTOM + 1)
#define BAR_H 24
#define BAR_W 214 // the search bar. The rest is for turning pages
#define RESULTS_Y (BAR_Y + BAR_H)
#define RESULTS_H (SCREEN_H - RESULTS_Y)
#define COLUMNS 5
#define COLUMN_W (BOTTOM_W / COLUMNS)
#define RESULT_CARD_W 54
#define RESULT_CARD_H 68
#define DRAG_DISTANCE 5
#define DOUBLE_TAP_FRAMES 24
#define EDGE 14 // near the ends of the deck, dragging a card scrolls
#define DIALOG_Y 62
#define ROW_H 34

typedef enum { NO_ACTION, NEW_DECK, LOAD_DECK, LEAVE } Action; // these need the changes to be saved
typedef enum { NO_DIALOG, MENU, UNSAVED, MISSING } Dialog;
typedef enum { NOTHING, IN_DECK, IN_RESULTS, SCROLLING } Place;

enum { MENU_NEW, MENU_LOAD, MENU_SAVE, MENU_LAYOUT, MENU_BACK, MENU_ROWS };

static bool s_columns; // the layout of the deck, kept while the app runs

static struct {
    Game *game;
    const char *folder;
    Finder finder;
    CardView view;

    Deck deck, saved; // the latter as it was loaded or saved
    bool hasSaved, changed;
    char file[DECK_NAME]; // that the deck is from, or empty
    u32 builtIn;          // that the deck is, or PACK_NONE
    DeckMissing missing;

    bool inDeck;             // whether the selected card is one of the deck
    int deckIndex, result;   // the selected cards. The page is that of the selected result
    float cardW, cardH;      // in the deck
    float resultW, resultH;
    float scroll;

    enum { EDITING, LOADING, SAVING } screen;
    Dialog dialog;
    int menuRow;
    Action pending; // once the deck is saved
    char notice[96]; // shown until the next button or touch

    bool touching, dragging;
    Place touched;
    int touchedIndex, startX, startY, touchX, touchY;
    float startScroll;
    u32 dragCard;
    int dragFrom; // in the deck, or -1
    int sinceTap; // frames since the last tap
} s;

// --- Layout ---
//
// The deck is in lines of overlapping cards, which are rows, or columns after changing the layout.

static float lineStep(void) // from one card to the next
{
    return s_columns ? fmaxf(12, floorf(s.cardH * 0.26f)) : fmaxf(14, floorf(s.cardW * 0.5f));
}

static float linePitch(void) // from one line to the next
{
    return (s_columns ? s.cardW : s.cardH) + 4;
}

static int perLine(void)
{
    float room = s_columns ? DECK_H - 2 * MARGIN - SCROLLBAR - s.cardH : BOTTOM_W - 2 * MARGIN - SCROLLBAR - s.cardW;
    return 1 + (int)(room / lineStep());
}

// Including room for one more card.
static float hiddenLength(void)
{
    float length = (s.deck.count / perLine() + 1) * linePitch() + 2 * MARGIN - 4;
    return fmaxf(0, length - (s_columns ? BOTTOM_W : DECK_H));
}

static void scrollTo(float position)
{
    s.scroll = fmaxf(0, fminf(hiddenLength(), position));
}

static void cardPosition(int index, float *x, float *y)
{
    float along = MARGIN + index % perLine() * lineStep();
    float across = MARGIN + index / perLine() * linePitch() - floorf(s.scroll);
    *x = s_columns ? across : along;
    *y = DECK_Y + (s_columns ? along : across);
}

static void showCard(int index)
{
    float start = index / perLine() * linePitch(), view = s_columns ? BOTTOM_W : DECK_H;
    if (s.scroll > start)
        scrollTo(start);
    if (s.scroll < start + linePitch() + 2 * MARGIN - view)
        scrollTo(start + linePitch() + 2 * MARGIN - view);
}

// The line at a point, and how far along it the point is.
static int lineAt(int x, int y, float *along)
{
    float across = (s_columns ? x : y - DECK_Y) - MARGIN + s.scroll;
    *along = (s_columns ? y - DECK_Y : x) - MARGIN;
    return across < 0 ? 0 : (int)(across / linePitch());
}

static int cardAt(int x, int y)
{
    float along;
    int line = lineAt(x, y, &along), first = line * perLine(), count = s.deck.count - first;
    if (count <= 0 || along < 0)
        return -1;
    count = count < perLine() ? count : perLine();
    int at = along / lineStep();
    if (at >= count)
        at = count - 1;
    return along < at * lineStep() + (s_columns ? s.cardH : s.cardW) ? first + at : -1;
}

// The index a card dropped into the deck gets.
static int gapAt(int x, int y)
{
    float along;
    int line = lineAt(x, y, &along), at = floorf(along / lineStep() + 0.5f);
    at = at < 0 ? 0 : at > perLine() ? perLine() : at;
    int index = line * perLine() + at;
    return index < s.deck.count ? index : s.deck.count;
}

// --- Selection ---

static int pageCount(void)
{
    int pages = (s.finder.count + COLUMNS - 1) / COLUMNS;
    return pages > 0 ? pages : 1;
}

static void turnPage(int direction)
{
    s.result = (s.result / COLUMNS + direction + pageCount()) % pageCount() * COLUMNS;
}

static void selectDeck(int index)
{
    if (index >= s.deck.count)
        index = s.deck.count - 1;
    s.inDeck = index >= 0;
    s.deckIndex = index >= 0 ? index : 0;
    if (s.inDeck)
        showCard(index);
}

static void selectResult(int index)
{
    if (s.finder.count == 0)
        return;
    s.inDeck = false;
    s.result = index;
}

// The selected card, or PACK_NONE.
static u32 selectedCard(void)
{
    if (s.inDeck)
        return s.deck.cards[s.deckIndex];
    return s.finder.count > 0 ? s.finder.cards[s.result] : PACK_NONE;
}

// After a search.
static void showResults(void)
{
    s.result = 0;
    selectResult(0);
}

static void moveInResults(u32 keys)
{
    if ((keys & KEY_DUP) && s.deck.count > 0)
        selectDeck(s.deckIndex);
    else if ((keys & KEY_DRIGHT) && s.finder.count > 0)
        s.result = (s.result + 1) % s.finder.count;
    else if ((keys & KEY_DLEFT) && s.finder.count > 0)
        s.result = (s.result + s.finder.count - 1) % s.finder.count;
}

static void moveInDeck(u32 keys)
{
    int per = perLine(), index = s.deckIndex, last = s.deck.count - 1;
    u32 next = s_columns ? KEY_DDOWN : KEY_DRIGHT, previous = s_columns ? KEY_DUP : KEY_DLEFT;
    u32 nextLine = s_columns ? KEY_DRIGHT : KEY_DDOWN, previousLine = s_columns ? KEY_DLEFT : KEY_DUP;
    // Down leads from the lowest cards to the results.
    bool lowest = s_columns ? index == last || index % per == per - 1 : index / per == last / per;
    if ((keys & KEY_DDOWN) && lowest) {
        selectResult(s.result);
        return;
    }
    if ((keys & next) && index < last)
        index++;
    else if ((keys & previous) && index > 0 && (!s_columns || index % per > 0))
        index--;
    else if ((keys & nextLine) && index / per < last / per)
        index = index + per < last ? index + per : last;
    else if ((keys & previousLine) && index >= per)
        index -= per;
    else
        return;
    selectDeck(index);
}

// --- Changes ---

static void say(const char *notice)
{
    snprintf(s.notice, sizeof s.notice, "%s", notice);
}

static void updateChanged(void)
{
    s.changed = s.deck.count > 0 && !(s.hasSaved && deckSame(&s.deck, &s.saved, s.game));
}

static bool insertCard(int index, u32 card)
{
    if (!deckInsert(&s.deck, index, card)) {
        snprintf(s.notice, sizeof s.notice, "A deck can have %d cards", DECK_MAX_CARDS);
        return false;
    }
    updateChanged();
    return true;
}

// Adds the selected result at the end, or removes the selected card of the deck.
static void actOnSelected(void)
{
    if (s.inDeck) {
        deckRemove(&s.deck, s.deckIndex);
        updateChanged();
        scrollTo(s.scroll);
        selectDeck(s.deckIndex); // now the next card
    } else if (s.finder.count > 0 && insertCard(s.deck.count, selectedCard())) {
        showCard(s.deck.count - 1);
        s.deckIndex = s.deck.count - 1;
    }
}

static void clearDeck(void)
{
    s.deck.count = 0;
    strcpy(s.deck.name, DECK_UNTITLED);
    s.hasSaved = s.changed = s.inDeck = false;
    s.file[0] = '\0';
    s.builtIn = PACK_NONE;
    s.deckIndex = 0;
    s.scroll = 0;
}

// Compares with this state from now on.
static void markSaved(void)
{
    s.saved = s.deck;
    s.hasSaved = true;
    s.changed = false;
}

static void showLoaded(void)
{
    markSaved();
    strcpy(s.file, s.builtIn == PACK_NONE ? s.deck.name : "");
    s.deckIndex = 0;
    s.scroll = 0;
    s.inDeck = s.deck.count > 0;
    if (s.missing.count > 0 || s.missing.excess > 0)
        s.dialog = MISSING;
}

static void openLoadMenu(void)
{
    s.screen = LOADING;
    deckLoadOpen(s.game, s.finder.search.reprint, s.folder);
}

static void openSaveMenu(void)
{
    if (s.deck.count == 0) {
        say("The deck has no cards to save");
        return;
    }
    s.screen = SAVING;
    deckTextSave(s.game, s.finder.search.reprint, s.folder, &s.deck, s.file);
}

// Returns false when the player leaves.
static bool perform(Action action)
{
    s.pending = NO_ACTION;
    if (action == NEW_DECK)
        clearDeck();
    else if (action == LOAD_DECK)
        openLoadMenu();
    return action != LEAVE;
}

// Asks first if there are changes.
static bool request(Action action)
{
    if (!s.changed)
        return perform(action);
    s.pending = action;
    s.dialog = UNSAVED;
    return true;
}

const char *editorOpen(Game *game, const char *folder)
{
    memset(&s, 0, sizeof s);
    s.game = game;
    s.folder = folder;
    if (!finderOpen(&s.finder, game))
        return "Not enough memory";
    bool wide = game->cardWidth > game->cardHeight;
    float scale = fminf((wide ? DECK_CARD_LONG : DECK_CARD_SHORT) / game->cardWidth,
                        (wide ? DECK_CARD_SHORT : DECK_CARD_LONG) / game->cardHeight);
    s.cardW = roundf(game->cardWidth * scale);
    s.cardH = roundf(game->cardHeight * scale);
    scale = fminf(RESULT_CARD_W / game->cardWidth, RESULT_CARD_H / game->cardHeight);
    s.resultW = roundf(game->cardWidth * scale);
    s.resultH = roundf(game->cardHeight * scale);
    s.sinceTap = DOUBLE_TAP_FRAMES;
    clearDeck();

    static DeckEntry entries[DECKS_MAX];
    if (decksFind(game, folder, entries) > 0)
        openLoadMenu();
    return NULL;
}

void editorClose(void)
{
    finderClose(&s.finder);
}

// --- Dialogs ---

static bool chooseRow(int row)
{
    s.dialog = NO_DIALOG;
    switch (row) {
    case MENU_NEW: return request(NEW_DECK);
    case MENU_LOAD: return request(LOAD_DECK);
    case MENU_SAVE: openSaveMenu(); break;
    case MENU_LAYOUT:
        s_columns = !s_columns;
        s.scroll = 0;
        if (s.inDeck)
            showCard(s.deckIndex);
        break;
    }
    return true;
}

static float menuTop(void)
{
    return (SCREEN_H - MENU_ROWS * ROW_H) / 2;
}

// The row of buttons at a touched point, or -1.
static int touchedRow(const Input *input, float top, int rows)
{
    int x = input->touch.px, y = input->touch.py;
    if (!(input->down & KEY_TOUCH) || x < 40 || x >= BOTTOM_W - 40 || y < top || y >= top + rows * ROW_H)
        return -1;
    return (y - top) / ROW_H;
}

static bool updateDialog(const Input *input)
{
    int row;
    switch (s.dialog) {
    case MENU:
        if (input->repeat & KEY_DOWN)
            s.menuRow = (s.menuRow + 1) % MENU_ROWS;
        if (input->repeat & KEY_UP)
            s.menuRow = (s.menuRow + MENU_ROWS - 1) % MENU_ROWS;
        row = touchedRow(input, menuTop(), MENU_ROWS);
        if (row >= 0 || (input->down & KEY_A))
            return chooseRow(row >= 0 ? row : s.menuRow);
        if (input->down & (KEY_B | KEY_START))
            s.dialog = NO_DIALOG;
        break;
    case UNSAVED:
        row = touchedRow(input, DIALOG_Y + 28, 3);
        if (row == 0 || (input->down & KEY_A)) {
            s.dialog = NO_DIALOG;
            openSaveMenu();
        } else if (row == 1 || (input->down & KEY_X)) {
            s.dialog = NO_DIALOG;
            return perform(s.pending);
        } else if (row == 2 || (input->down & KEY_B)) {
            s.dialog = NO_DIALOG;
            s.pending = NO_ACTION;
        }
        break;
    case MISSING:
        if (input->down & (KEY_A | KEY_B | KEY_TOUCH))
            s.dialog = NO_DIALOG;
        break;
    case NO_DIALOG:
        break;
    }
    return true;
}

static void updateLoading(const Input *input)
{
    static Deck deck;
    static DeckMissing missing;
    u32 builtIn;
    LoadResult result = deckLoadUpdate(input, &deck, &missing, &builtIn);
    if (result != LOAD_OPEN)
        s.screen = EDITING;
    if (result == LOAD_DONE) {
        s.deck = deck;
        s.missing = missing;
        s.builtIn = builtIn;
        showLoaded();
    }
}

static bool updateSaving(const Input *input)
{
    TextResult result = deckTextUpdate(input);
    if (result == TEXT_OPEN)
        return true;
    s.screen = EDITING;
    if (result == TEXT_CLOSED) {
        s.pending = NO_ACTION;
        return true;
    }
    strcpy(s.deck.name, deckTextName());
    strcpy(s.file, s.deck.name);
    s.builtIn = PACK_NONE;
    markSaved();
    say("The deck was saved");
    return perform(s.pending);
}

// --- Touch ---

static bool tapBars(void)
{
    int x = s.startX;
    if (s.startY < TITLE_H) {
        if (x < BACK_W)
            return request(LEAVE);
        if (x >= BUTTONS_X)
            return chooseRow((x - BUTTONS_X) / BUTTON_W); // the first rows of the menu
        s.dialog = MENU;
        s.menuRow = 0;
    } else if (s.startY >= BAR_Y && s.startY < RESULTS_Y) {
        if (x >= BAR_W)
            turnPage(x < (BAR_W + BOTTOM_W) / 2 ? -1 : 1);
        else if (x >= BAR_W - FINDER_FUNNEL_W)
            finderFilter(&s.finder);
        else if (finderType(&s.finder))
            showResults();
    }
    return true;
}

static bool tap(void)
{
    if (s.touched != IN_DECK && s.touched != IN_RESULTS)
        return s.touched == SCROLLING || tapBars();
    bool inDeck = s.touched == IN_DECK;
    bool again = s.sinceTap < DOUBLE_TAP_FRAMES && s.inDeck == inDeck &&
                 s.touchedIndex == (inDeck ? s.deckIndex : s.result);
    if (inDeck)
        selectDeck(s.touchedIndex);
    else
        selectResult(s.touchedIndex);
    s.sinceTap = again ? DOUBLE_TAP_FRAMES : 0;
    if (again)
        actOnSelected();
    return true;
}

static void startDrag(void)
{
    s.dragging = true;
    if (s.touched == IN_DECK) {
        s.dragFrom = s.touchedIndex;
        s.dragCard = s.deck.cards[s.dragFrom];
        deckRemove(&s.deck, s.dragFrom);
        s.deckIndex = s.dragFrom < s.deck.count ? s.dragFrom : 0;
        s.inDeck = s.inDeck && s.deck.count > 0;
    } else {
        s.dragFrom = -1;
        s.dragCard = s.finder.cards[s.touchedIndex];
        selectResult(s.touchedIndex);
    }
}

static bool isOverDeck(void)
{
    return s.touchY >= DECK_Y && s.touchY < DECK_BOTTOM;
}

static void endDrag(void)
{
    s.dragging = false;
    int index = isOverDeck() ? gapAt(s.touchX, s.touchY) : s.dragFrom;
    bool remove = s.dragFrom >= 0 && s.touchY >= DECK_BOTTOM;
    if (index >= 0 && !remove && insertCard(index, s.dragCard)) {
        selectDeck(index);
        return;
    }
    updateChanged();
    scrollTo(s.scroll);
    if (remove)
        selectDeck(s.dragFrom);
}

static void dragScrollbar(void)
{
    // The bar is as long as the part of the deck that is visible.
    float view = s_columns ? BOTTOM_W : DECK_H, hidden = hiddenLength();
    float moved = s_columns ? s.touchX - s.startX : s.touchY - s.startY;
    scrollTo(s.startScroll + moved * (hidden + view) / view);
}

static bool isScrollbar(int x, int y)
{
    return hiddenLength() > 0 && (s_columns ? y >= DECK_BOTTOM - SCROLLBAR : x >= BOTTOM_W - SCROLLBAR);
}

static void startTouch(const Input *input)
{
    s.touching = true;
    s.startX = s.touchX = input->touch.px;
    s.startY = s.touchY = input->touch.py;
    s.startScroll = s.scroll;
    s.touched = NOTHING;
    if (s.startY >= DECK_Y && s.startY < DECK_BOTTOM) {
        s.touchedIndex = isScrollbar(s.startX, s.startY) ? -1 : cardAt(s.startX, s.startY);
        s.touched = s.touchedIndex >= 0 ? IN_DECK : SCROLLING;
    } else if (s.startY >= RESULTS_Y) {
        s.touchedIndex = s.result / COLUMNS * COLUMNS + s.startX / COLUMN_W;
        s.touched = s.touchedIndex < s.finder.count ? IN_RESULTS : SCROLLING;
    }
}

static bool updateTouch(const Input *input)
{
    if (s.sinceTap < DOUBLE_TAP_FRAMES)
        s.sinceTap++;
    if (input->down & KEY_TOUCH) {
        startTouch(input);
    } else if (s.touching && (input->held & KEY_TOUCH)) {
        s.touchX = input->touch.px;
        s.touchY = input->touch.py;
        bool moved = abs(s.touchX - s.startX) > DRAG_DISTANCE || abs(s.touchY - s.startY) > DRAG_DISTANCE;
        if (s.touched == SCROLLING && isScrollbar(s.startX, s.startY))
            dragScrollbar();
        else if (moved && !s.dragging && (s.touched == IN_DECK || s.touched == IN_RESULTS))
            startDrag();
    } else if (s.touching) {
        s.touching = false;
        if (s.dragging)
            endDrag();
        else if (abs(s.touchX - s.startX) <= DRAG_DISTANCE && abs(s.touchY - s.startY) <= DRAG_DISTANCE)
            return tap();
    }
    if (s.dragging && isOverDeck()) {
        float along = s_columns ? s.touchX : s.touchY - DECK_Y, view = s_columns ? BOTTOM_W : DECK_H;
        if (along < EDGE)
            scrollTo(s.scroll - 3);
        else if (along >= view - EDGE)
            scrollTo(s.scroll + 3);
    }
    return true;
}

// --- Input ---

bool editorUpdate(const Input *input)
{
    if (input->down)
        s.notice[0] = '\0';
    if (s.screen == LOADING) {
        updateLoading(input);
        return true;
    }
    if (s.screen == SAVING)
        return updateSaving(input);
    if (s.finder.filtering) {
        if (finderUpdate(&s.finder, input))
            showResults();
        return true;
    }
    if (s.dialog)
        return updateDialog(input);

    if (!updateTouch(input))
        return false;
    if (s.touching || s.dialog || s.screen != EDITING || s.finder.filtering)
        return true; // buttons wait, so that the touched card stays the one that moves

    if (input->down & KEY_B)
        return request(LEAVE);
    if (input->down & KEY_START) {
        s.dialog = MENU;
        s.menuRow = 0;
    } else if (input->down & KEY_X) {
        finderFilter(&s.finder);
    } else if (input->down & KEY_Y) {
        if (finderType(&s.finder))
            showResults();
    } else if (input->down & KEY_A) {
        actOnSelected();
    } else if (input->repeat & KEY_R) {
        turnPage(1);
    } else if (input->repeat & KEY_L) {
        turnPage(-1);
    } else if (s.inDeck) {
        moveInDeck(input->repeat);
    } else {
        moveInResults(input->repeat);
    }

    u32 card = selectedCard();
    if (card != PACK_NONE) {
        cardViewShow(&s.view, s.game, card);
        if (input->down & (KEY_CPAD_LEFT | KEY_CPAD_RIGHT))
            cardViewTurn(&s.view);
        cardViewScroll(&s.view, input);
    }
    return true;
}

// --- Top screen ---

void editorDrawTop(void)
{
    if (s.screen == LOADING) {
        deckLoadDrawTop();
    } else if (s.screen == SAVING) {
        deckTextDrawTop();
    } else if (s.finder.filtering) {
        filterDrawTop();
    } else {
        drawBackground(TOP_W, 0, SCREEN_H);
        u32 card = s.dragging ? s.dragCard : selectedCard();
        if (card != PACK_NONE) {
            cardViewShow(&s.view, s.game, card);
            cardViewDraw(&s.view, s.inDeck ? "A: remove   Y: search   X: filter\nCircle Pad: turn over   START: menu"
                                           : "A: add   Y: search   X: filter\nCircle Pad: turn over   START: menu");
        } else {
            drawText("No cards found", 20, 20, 0.7f, CLR_GOLD, 0);
            drawText("Y: search   X: filter   START: menu   B: main menu", 20, 212, 0.5f, CLR_GOLD_DARK, 0);
        }
    }
    if (s.notice[0] && s.screen == EDITING) {
        C2D_DrawRectSolid(0, 0, 0.5f, TOP_W, 24, CLR_MAROON_DARK);
        drawTextCentered(s.notice, TOP_W / 2, 12, 0.5f, CLR_TEXT);
    }
}

// --- Bottom screen ---

static void drawCard(u32 card, float x, float y, float width, float height, bool selected)
{
    float edge = selected ? 2 : 1;
    C2D_DrawRectSolid(x - edge, y - edge, 0.5f, width + 2 * edge, height + 2 * edge,
                      selected ? CLR_SELECTED : COLOR(0x20, 0x20, 0x20));
    if (!drawImage(s.game->pack.cards[card].image, IMAGE_THUMB, x, y, width, height))
        C2D_DrawRectSolid(x, y, 0.5f, width, height, CLR_MAROON);
}

static void drawDeck(void)
{
    int per = perLine(), first = (int)(s.scroll / linePitch()) * per;
    int selected = s.inDeck && !s.dragging ? s.deckIndex : -1;
    float x, y;
    if (s.deck.count == 0 && !s.dragging) {
        drawTextCentered("This deck is empty.", BOTTOM_W / 2, DECK_Y + 44, 0.5f, CLR_TEXT);
        drawTextCentered("Drag cards here, or double tap them to add them.", BOTTOM_W / 2, DECK_Y + 64, 0.45f, CLR_TEXT);
    }
    for (int i = first; i < s.deck.count; i++) {
        cardPosition(i, &x, &y);
        if (s_columns ? x >= BOTTOM_W : y >= DECK_BOTTOM)
            break;
        drawCard(s.deck.cards[i], x, y, s.cardW, s.cardH, i == selected);
    }
    float hidden = hiddenLength();
    if (hidden > 0) {
        float view = s_columns ? BOTTOM_W : DECK_H, bar = view * view / (hidden + view);
        float start = (view - bar) * s.scroll / hidden;
        if (s_columns) {
            C2D_DrawRectSolid(0, DECK_BOTTOM - 8, 0.5f, BOTTOM_W, 8, CLR_PANEL);
            C2D_DrawRectSolid(start, DECK_BOTTOM - 7, 0.5f, bar, 6, CLR_GOLD_DARK);
        } else {
            C2D_DrawRectSolid(BOTTOM_W - 8, DECK_Y, 0.5f, 8, DECK_H, CLR_PANEL);
            C2D_DrawRectSolid(BOTTOM_W - 7, DECK_Y + start, 0.5f, 6, bar, CLR_GOLD_DARK);
        }
    }
}

static void drawDragged(void)
{
    drawCard(s.dragCard, s.touchX - floorf(s.resultW / 2), s.touchY - floorf(s.resultH / 2), s.resultW, s.resultH,
             s.dragFrom < 0 || s.touchY < DECK_BOTTOM);
    if (!isOverDeck())
        return;
    // Where the card will go.
    float x, y;
    cardPosition(gapAt(s.touchX, s.touchY), &x, &y);
    if (s_columns)
        C2D_DrawRectSolid(x, y - 2, 0.5f, s.cardW, 3, CLR_SELECTED);
    else
        C2D_DrawRectSolid(x - 2, y, 0.5f, 3, s.cardH, CLR_SELECTED);
}

static void drawTop(void)
{
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, TITLE_H, CLR_PANEL);
    C2D_DrawRectSolid(0, TITLE_H - 1, 0.5f, BOTTOM_W, 1, CLR_GOLD_DARK);
    drawBackButton(1, 1, BACK_W - 2, TITLE_H - 3);
    char count[8], name[DECK_NAME * 2];
    snprintf(count, sizeof count, "%d", s.deck.count);
    float right = BUTTONS_X - 6, middle = TITLE_H / 2 - 1;
    drawTextRight(count, right, middle, 0.5f, CLR_TEXT);
    const char *title = s.builtIn == PACK_NONE ? s.deck.name : packDeckName(&s.game->pack, s.builtIn);
    // The star has to stay visible after a long name.
    float room = right - textWidth(count, 0.5f) - 8 - BACK_W - 4, star = s.changed ? textWidth("*", 0.5f) : 0;
    snprintf(name, sizeof name, "%s", title);
    drawTextFit(name, BACK_W + 4, middle, 0.5f, CLR_GOLD, room - star);
    if (s.changed)
        drawTextFit("*", BACK_W + 4 + fminf(textWidth(name, 0.5f), room - star), middle, 0.5f, CLR_GOLD, 20);
    static const char *const buttons[] = {"New", "Load", "Save"};
    for (int i = 0; i < 3; i++)
        drawButton(buttons[i], BUTTONS_X + i * BUTTON_W + 1, 1, BUTTON_W - 2, TITLE_H - 3, false);
}

static void drawResults(void)
{
    drawBackground(BOTTOM_W, DECK_BOTTOM, SCREEN_H - DECK_BOTTOM);
    C2D_DrawRectSolid(0, DECK_BOTTOM, 0.5f, BOTTOM_W, BAR_H + 1, CLR_PANEL);
    finderDrawBar(&s.finder, 2, BAR_Y + 1, BAR_W - 2, BAR_H - 2);
    char text[32];
    float middle = (BAR_W + BOTTOM_W) / 2, y = BAR_Y + BAR_H / 2;
    snprintf(text, sizeof text, "%d/%d", s.result / COLUMNS + 1, pageCount());
    drawTextCentered(text, middle, y, fminf(0.45f, 56 / textWidth(text, 1)), CLR_TEXT);
    C2D_DrawTriangle(BAR_W + 6, y, CLR_TEXT, BAR_W + 14, y - 6, CLR_TEXT, BAR_W + 14, y + 6, CLR_TEXT, 0.5f);
    C2D_DrawTriangle(BOTTOM_W - 6, y, CLR_TEXT, BOTTOM_W - 14, y - 6, CLR_TEXT, BOTTOM_W - 14, y + 6, CLR_TEXT, 0.5f);

    int first = s.result / COLUMNS * COLUMNS;
    if (s.finder.count == 0)
        drawTextCentered("No cards found", BOTTOM_W / 2, RESULTS_Y + RESULTS_H / 2, 0.5f, CLR_TEXT);
    for (int i = first; i < first + COLUMNS && i < s.finder.count; i++)
        drawCard(s.finder.cards[i], (i - first) * COLUMN_W + floorf((COLUMN_W - s.resultW) / 2),
                 RESULTS_Y + floorf((RESULTS_H - s.resultH) / 2), s.resultW, s.resultH, !s.inDeck && i == s.result);

    // Load the next and previous pages ahead, also those round the ends.
    C2D_Image ignored;
    for (int side = 1; side >= -1; side -= 2) {
        int other = (first / COLUMNS + side + pageCount()) % pageCount() * COLUMNS;
        for (int i = other; i < other + COLUMNS && i < s.finder.count; i++)
            imageGet(s.game->pack.cards[s.finder.cards[i]].image, IMAGE_THUMB, &ignored);
    }
}

static void drawPanel(float y, float height)
{
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, C2D_Color32(0, 0, 0, 0xA0));
    C2D_DrawRectSolid(28, y, 0.5f, BOTTOM_W - 56, height, CLR_GOLD_DARK);
    C2D_DrawRectSolid(29, y + 1, 0.5f, BOTTOM_W - 58, height - 2, CLR_PANEL);
}

static void drawRow(const char *text, float top, int row, bool focused)
{
    drawButton(text, 40, top + row * ROW_H + 2, BOTTOM_W - 80, ROW_H - 4, focused);
}

static void drawMissing(void)
{
    int listed = s.missing.kinds < DECK_MAX_MISSING ? s.missing.kinds : DECK_MAX_MISSING;
    char text[GAME_TEXT + 48];
    float y = 34;
    drawPanel(14, SCREEN_H - 28);
    drawTextCentered("This deck is incomplete", BOTTOM_W / 2, 28, 0.55f, CLR_GOLD);
    snprintf(text, sizeof text, "Loaded cards: %d   Missing cards: %d", s.deck.count, s.missing.count);
    drawTextCentered(text, BOTTOM_W / 2, y += 14, 0.45f, CLR_TEXT);
    if (s.missing.excess > 0) {
        snprintf(text, sizeof text, "%d more did not fit into the deck", s.missing.excess);
        drawTextCentered(text, BOTTOM_W / 2, y += 14, 0.45f, CLR_TEXT);
    }
    if (listed > 0)
        drawTextFit("Not found in this game:", 40, y += 18, 0.45f, CLR_GOLD_DARK, BOTTOM_W - 80);
    for (int i = 0; i < listed; i++) {
        snprintf(text, sizeof text, "%d x %s", s.missing.list[i].count, s.missing.list[i].name);
        drawTextFit(text, 40, y += 13, 0.42f, CLR_TEXT, BOTTOM_W - 80);
    }
    if (s.missing.kinds > listed)
        drawTextFit("...", 40, y + 11, 0.42f, CLR_TEXT, 40);
    drawButton("A: OK", 100, SCREEN_H - 46, 120, 26, false);
}

static void drawDialog(void)
{
    if (s.dialog == MENU) {
        const char *const rows[MENU_ROWS] = {"New deck", "Load a deck...", "Save the deck...",
                                             s_columns ? "Show the deck in rows" : "Show the deck in columns",
                                             "Back to the deck"};
        drawPanel(menuTop() - 6, MENU_ROWS * ROW_H + 12);
        for (int i = 0; i < MENU_ROWS; i++)
            drawRow(rows[i], menuTop(), i, i == s.menuRow);
    } else if (s.dialog == UNSAVED) {
        drawPanel(DIALOG_Y, 28 + 3 * ROW_H + 6);
        drawTextCentered("The deck has unsaved changes.", BOTTOM_W / 2, DIALOG_Y + 15, 0.5f, CLR_TEXT);
        drawRow("A: Save", DIALOG_Y + 28, 0, false);
        drawRow("X: Do not save", DIALOG_Y + 28, 1, false);
        drawRow("B: Cancel", DIALOG_Y + 28, 2, false);
    } else if (s.dialog == MISSING) {
        drawMissing();
    }
}

void editorDrawBottom(void)
{
    if (s.screen == LOADING) {
        deckLoadDrawBottom();
        return;
    }
    if (s.screen == SAVING) {
        deckTextDrawBottom();
        return;
    }
    if (s.finder.filtering) {
        filterDrawBottom();
        return;
    }
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    drawDeck();
    drawResults();
    drawTop();
    if (s.dragging)
        drawDragged();
    drawDialog();
}
