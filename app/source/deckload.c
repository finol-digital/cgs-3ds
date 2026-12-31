// SPDX-License-Identifier: MIT

#include "deckload.h"

#include "decktext.h"
#include "text.h"
#include "ui.h"

#include <math.h>
#include <string.h>

#define BUTTONS_Y 210
#define VIEW_H (BUTTONS_Y - TITLE_H)
#define MARGIN 8
#define ROW_H 32
#define BUTTON_H 27
#define PREVIEW_FRAMES 8 // that the focus has to stay, as reading takes a while
#define PREVIEW_Y 56
#define PREVIEW_LINES 12
#define LINE_H 13

static const int s_buttonX[] = {0, 102, 170, 248, BOTTOM_W}; // where they start, and the end

static struct {
    const Game *game;
    const bool *reprint;
    const char *folder;
    DeckEntry entries[DECKS_MAX];
    int count, focus;
    Scroll scroll;
    bool asking, writing; // whether to delete the deck; in the menu for its text
    const char *message;
    char text[DECKS_TEXT]; // of the focused deck, once it was read
    bool hasText;
    int focusFrames;
} s;

static void focusOn(int row)
{
    s.focus = row;
    s.hasText = false;
    s.text[0] = '\0';
    s.focusFrames = 0;
    s.message = NULL;
}

static void findDecks(void)
{
    s.count = decksFind(s.game, s.folder, s.entries);
    focusOn(s.focus < s.count ? s.focus : s.count > 0 ? s.count - 1 : 0);
}

void deckLoadOpen(const Game *game, const bool *reprint, const char *folder)
{
    s.game = game;
    s.reprint = reprint;
    s.folder = folder;
    s.focus = 0;
    s.scroll = (Scroll){0};
    s.asking = s.writing = false;
    findDecks();
}

static const DeckEntry *focused(void)
{
    return s.count > 0 ? &s.entries[s.focus] : NULL;
}

static float hiddenHeight(void)
{
    return fmaxf(0, s.count * ROW_H + MARGIN - VIEW_H);
}

static void readText(void)
{
    static Deck deck;
    static DeckMissing missing;
    const DeckEntry *entry = focused();
    if (s.hasText || !entry)
        return;
    s.hasText = true;
    if (entry->builtIn == PACK_NONE) {
        s.message = decksReadText(s.folder, entry->name, s.text);
        if (s.message)
            s.text[0] = '\0';
        return;
    }
    deckReadBuiltIn(&deck, s.game, entry->builtIn, &missing);
    if (!deckWrite(&deck, s.game, s.reprint, s.text, sizeof s.text))
        s.message = "The deck is too large";
}

// --- Input ---

static LoadResult load(const DeckEntry *entry, Deck *deck, DeckMissing *missing, u32 *builtIn)
{
    if (!entry)
        return LOAD_OPEN;
    s.message = decksLoad(s.game, s.folder, entry, deck, missing);
    *builtIn = entry->builtIn;
    return s.message ? LOAD_OPEN : LOAD_DONE;
}

static bool canDelete(void)
{
    return focused() && focused()->builtIn == PACK_NONE;
}

static void askToDelete(void)
{
    s.asking = canDelete();
    s.scroll.touching = false;
}

static void edit(void)
{
    if (!focused())
        return;
    readText();
    if (s.message)
        return;
    deckTextEdit(s.game, s.folder, focused()->name, s.text);
    s.writing = true;
}

static void writeNew(void)
{
    deckTextEdit(s.game, s.folder, DECK_UNTITLED, "");
    s.writing = true;
}

static LoadResult tap(int x, int y, Deck *deck, DeckMissing *missing, u32 *builtIn)
{
    if (y < TITLE_H)
        return x >= BOTTOM_W - 40 ? LOAD_CLOSED : LOAD_OPEN;
    if (y >= BUTTONS_Y) {
        int button = 0;
        while (x >= s_buttonX[button + 1])
            button++;
        switch (button) {
        case 0: writeNew(); break;
        case 1: edit(); break;
        case 2: askToDelete(); break;
        default: return load(focused(), deck, missing, builtIn);
        }
        return LOAD_OPEN;
    }
    int row = floorf((y - TITLE_H - MARGIN / 2 + s.scroll.position) / ROW_H);
    if (row < 0 || row >= s.count)
        return LOAD_OPEN;
    if (row == s.focus)
        return load(focused(), deck, missing, builtIn);
    focusOn(row);
    return LOAD_OPEN;
}

LoadResult deckLoadUpdate(const Input *input, Deck *deck, DeckMissing *missing, u32 *builtIn)
{
    if (s.writing) {
        TextResult result = deckTextUpdate(input);
        s.writing = result == TEXT_OPEN;
        if (result == TEXT_SAVED) {
            DeckEntry saved = {.builtIn = PACK_NONE};
            strcpy(saved.name, deckTextName());
            findDecks();
            return load(&saved, deck, missing, builtIn);
        }
        return LOAD_OPEN;
    }
    if (s.asking) {
        Answer answer = questionUpdate(input);
        s.asking = answer == ANSWER_NONE;
        if (answer == ANSWER_YES) {
            bool deleted = decksDelete(s.folder, focused()->name);
            findDecks();
            if (!deleted)
                s.message = "The deck could not be deleted";
        }
        return LOAD_OPEN;
    }

    if (input->down & KEY_B)
        return LOAD_CLOSED;
    if (input->down & KEY_A)
        return load(focused(), deck, missing, builtIn);
    if (input->down & KEY_X)
        askToDelete();
    else if (input->down & KEY_Y)
        edit();
    else if (input->down & KEY_START)
        writeNew();
    else if (s.count > 0 && (input->repeat & (KEY_DOWN | KEY_UP))) {
        focusOn((s.focus + (input->repeat & KEY_DOWN ? 1 : s.count - 1)) % s.count);
        scrollShow(&s.scroll, s.focus * ROW_H, ROW_H + MARGIN, VIEW_H);
    }
    if (s.asking || s.writing)
        return LOAD_OPEN;
    if (++s.focusFrames == PREVIEW_FRAMES)
        readText();
    if (scrollTouch(&s.scroll, input, hiddenHeight()))
        return tap(s.scroll.startX, s.scroll.startY, deck, missing, builtIn);
    return LOAD_OPEN;
}

// --- Drawing ---

// The first lines of the text, in two columns.
static void drawPreview(void)
{
    const char *line = s.text;
    for (int i = 0; i < 2 * PREVIEW_LINES && *line;) {
        size_t length = strcspn(line, "\n");
        char text[256];
        textCopy(text, sizeof text, line, length);
        line += length + (line[length] == '\n');
        if (strncmp(text, "###", 3) == 0 || text[0] == '\0' || text[0] == '\r')
            continue;
        bool last = i == 2 * PREVIEW_LINES - 1 && *line;
        drawTextFit(last ? "..." : text, 20 + i / PREVIEW_LINES * 184, PREVIEW_Y + i % PREVIEW_LINES * LINE_H + LINE_H / 2,
                    0.42f, text[0] == '#' ? CLR_GOLD_DARK : CLR_TEXT, 176);
        i++;
    }
}

void deckLoadDrawTop(void)
{
    if (s.writing) {
        deckTextDrawTop();
        return;
    }
    drawBackground(TOP_W, 0, SCREEN_H);
    const DeckEntry *entry = focused();
    if (entry) {
        drawTextFit(decksTitle(s.game, entry), 20, 22, 0.7f, CLR_GOLD, TOP_W - 40);
        drawTextFit(entry->builtIn == PACK_NONE ? "Your deck" : "Built-in deck", 20, 42, 0.45f, CLR_GOLD_DARK, 300);
        C2D_DrawRectSolid(12, PREVIEW_Y - 4, 0.5f, TOP_W - 24, PREVIEW_LINES * LINE_H, C2D_Color32(0, 0, 0, 0x80));
        drawPreview();
    } else {
        drawText("This game has no decks yet.", 20, 20, 0.6f, CLR_TEXT, TOP_W - 40);
    }
    if (s.message) {
        C2D_DrawRectSolid(0, 176, 0.5f, TOP_W, 32, CLR_MAROON_DARK);
        drawTextCentered(s.message, TOP_W / 2, 192, 0.55f, CLR_TEXT);
    }
    C2D_DrawRectSolid(0, 214, 0.5f, TOP_W, SCREEN_H - 214, CLR_PANEL);
    drawTextCentered("A: load   X: delete   Y: edit as text   START: write a new one   B: close", TOP_W / 2, 227, 0.42f,
                     CLR_GOLD_DARK);
}

void deckLoadDrawBottom(void)
{
    if (s.writing) {
        deckTextDrawBottom();
        return;
    }
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    if (s.count == 0)
        drawTextCentered("No decks found", BOTTOM_W / 2, 110, 0.55f, CLR_TEXT);
    for (int i = 0; i < s.count; i++) {
        float y = floorf(TITLE_H + MARGIN + i * ROW_H - s.scroll.position);
        if (y >= BUTTONS_Y || y + BUTTON_H <= TITLE_H)
            continue;
        bool builtIn = s.entries[i].builtIn != PACK_NONE;
        drawButton("", MARGIN, y, BOTTOM_W - 2 * MARGIN, BUTTON_H, i == s.focus);
        drawTextFit(decksTitle(s.game, &s.entries[i]), MARGIN + 10, y + BUTTON_H / 2, 0.52f, CLR_TEXT,
                    BOTTOM_W - 2 * MARGIN - (builtIn ? 76 : 20));
        if (builtIn)
            drawTextRight("built-in", BOTTOM_W - MARGIN - 8, y + BUTTON_H / 2, 0.4f, CLR_GOLD_DARK);
    }
    float hidden = hiddenHeight();
    if (hidden > 0) {
        float bar = VIEW_H * VIEW_H / (hidden + VIEW_H);
        C2D_DrawRectSolid(BOTTOM_W - 3, TITLE_H + (VIEW_H - bar) * s.scroll.position / hidden, 0.5f, 3, bar, CLR_MAROON);
    }

    drawTitleBar("Load Deck");
    C2D_DrawRectSolid(0, BUTTONS_Y, 0.5f, BOTTOM_W, SCREEN_H - BUTTONS_Y, CLR_PANEL);
    static const char *const buttons[] = {"START: New", "Y: Edit", "X: Delete", "A: Load"};
    for (int i = 0; i < 4; i++) {
        bool usable = i == 2 ? canDelete() : i == 0 || s.count > 0;
        float x = s_buttonX[i] + 1, width = s_buttonX[i + 1] - s_buttonX[i] - 2, height = SCREEN_H - BUTTONS_Y - 4;
        if (usable)
            drawButton(buttons[i], x, BUTTONS_Y + 2, width, height, false);
        else
            drawDisabledButton(buttons[i], x, BUTTONS_Y + 2, width, height);
    }
    if (s.asking) {
        char text[DECK_NAME + 16];
        snprintf(text, sizeof text, "Delete %s?", focused()->name);
        drawQuestion(text, NULL);
    }
}
