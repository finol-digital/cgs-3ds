// SPDX-License-Identifier: MIT

#include "decktext.h"

#include "text.h"
#include "ui.h"

#include <math.h>
#include <string.h>

#define NAME_Y (TITLE_H + 6)
#define NAME_H 24
#define NAME_X 56
#define TEXT_Y (NAME_Y + NAME_H + 6)
#define BUTTONS_Y 210
#define VIEW_H (BUTTONS_Y - 4 - TEXT_Y)
#define MARGIN 8
#define LINE_H 13

static struct {
    const Game *game;
    const bool *reprint;
    const char *folder;
    const Deck *deck; // NULL while editing a text
    bool edited;      // the text, which is then no longer that of the deck
    char name[DECK_NAME], ownName[DECK_NAME];
    char text[DECKS_TEXT];
    const char *message;
    int lines;
    Scroll scroll;
    enum { NOTHING, OVERWRITE, CLEAR } asking;
} s;

static void countLines(void)
{
    s.lines = 0;
    for (const char *c = s.text; *c; c += *c == '\n') {
        c += strcspn(c, "\n");
        s.lines++;
    }
}

static void formatDeck(void)
{
    static Deck named;
    named = *s.deck;
    strcpy(named.name, s.name);
    if (!deckWrite(&named, s.game, s.reprint, s.text, sizeof s.text))
        s.message = "This deck is too large to save";
    countLines();
}

static void open(const Game *game, const char *folder, const char *name)
{
    s.game = game;
    s.folder = folder;
    s.message = NULL;
    s.edited = false;
    s.scroll = (Scroll){0};
    s.asking = NOTHING;
    strcpy(s.name, name);
    decksSafeName(s.name);
}

void deckTextSave(const Game *game, const bool *reprint, const char *folder, const Deck *deck, const char *ownName)
{
    open(game, folder, deck->name);
    s.reprint = reprint;
    s.deck = deck;
    strcpy(s.ownName, ownName);
    formatDeck();
}

void deckTextEdit(const Game *game, const char *folder, const char *name, const char *text)
{
    open(game, folder, name);
    s.deck = NULL;
    s.ownName[0] = '\0';
    textCopy(s.text, sizeof s.text, text, strlen(text));
    countLines();
}

const char *deckTextName(void)
{
    return s.name;
}

const char *deckTextEdited(void)
{
    return s.edited ? s.text : NULL;
}

// --- Input ---

static void typeName(void)
{
    if (!inputText("Deck name", s.name, sizeof s.name, false))
        return;
    decksSafeName(s.name);
    s.message = NULL;
    if (s.deck && !s.edited)
        formatDeck();
}

static void typeText(void)
{
    if (strlen(s.text) > INPUT_LINES_MAX) {
        s.message = "This text is too long to edit on the console";
        return;
    }
    if (inputLines("<Quantity> <Card Name>", s.text, sizeof s.text)) {
        s.message = NULL;
        s.edited = true;
        countLines();
    }
}

static TextResult write(void)
{
    if (decksWriteText(s.folder, s.name, s.text))
        return TEXT_SAVED;
    s.message = "The deck could not be saved to the SD card";
    return TEXT_OPEN;
}

static TextResult save(void)
{
    if (s.deck && !s.edited) {
        formatDeck();
        if (s.message)
            return TEXT_OPEN;
    }
    if (!textSame(s.name, s.ownName) && decksExists(s.folder, s.name)) {
        s.asking = OVERWRITE;
        return TEXT_OPEN;
    }
    return write();
}

static void clear(void)
{
    if (s.text[0])
        s.asking = CLEAR;
}

static int buttonCount(void)
{
    return s.deck ? 3 : 4;
}

static TextResult tap(int x, int y)
{
    if (y < TITLE_H)
        return x >= BOTTOM_W - 40 ? TEXT_CLOSED : TEXT_OPEN;
    if (y < TEXT_Y) {
        typeName();
    } else if (y < BUTTONS_Y) {
        typeText();
    } else {
        int button = x * buttonCount() / BOTTOM_W;
        if (button == buttonCount() - 1)
            return save();
        if (button == 0)
            typeName();
        else if (button == 1)
            typeText();
        else
            clear();
    }
    return TEXT_OPEN;
}

TextResult deckTextUpdate(const Input *input)
{
    if (s.asking) {
        Answer answer = questionUpdate(input);
        bool overwrite = s.asking == OVERWRITE;
        if (answer == ANSWER_NONE)
            return TEXT_OPEN;
        s.asking = NOTHING;
        if (answer == ANSWER_NO)
            return TEXT_OPEN;
        if (overwrite)
            return write();
        s.text[0] = '\0';
        s.lines = 0;
        return TEXT_OPEN;
    }
    bool tapped = scrollTouch(&s.scroll, input, s.lines * LINE_H + 8 - VIEW_H);
    if (input->down & KEY_B)
        return TEXT_CLOSED;
    if (input->down & KEY_A)
        return save();
    if (input->down & KEY_Y)
        typeName();
    else if (input->down & KEY_X)
        typeText();
    else if ((input->down & KEY_R) && !s.deck)
        clear();
    else if (input->repeat & KEY_DDOWN)
        s.scroll.position += LINE_H * 3; // kept in range in the next frame
    else if (input->repeat & KEY_DUP)
        s.scroll.position = fmaxf(0, s.scroll.position - LINE_H * 3);
    else if (input->circle.dy > 20 || input->circle.dy < -20)
        s.scroll.position = fmaxf(0, s.scroll.position - input->circle.dy / 20.0f);
    return tapped ? tap(s.scroll.startX, s.scroll.startY) : TEXT_OPEN;
}

// --- Drawing ---

void deckTextDrawTop(void)
{
    drawBackground(TOP_W, 0, SCREEN_H);
    float y = drawText(s.deck ? "Save the deck" : "Write a deck", 20, 14, 0.7f, CLR_GOLD, TOP_W - 40) + 10;
    if (s.deck) {
        char text[DECK_NAME + 64];
        snprintf(text, sizeof text, "%d card%s for %s", s.deck->count, s.deck->count == 1 ? "" : "s", s.game->name);
        if (!s.edited) // the text may have other cards
            y = drawText(text, 20, y, 0.55f, CLR_TEXT, TOP_W - 40) + 8;
        drawText("Saved decks can also be played with: choose \"Load a deck...\" in the menu of the table.", 20, y, 0.55f,
                 CLR_TEXT, TOP_W - 40);
    } else {
        drawText("On each line, enter:\n<Quantity> <Card Name>\n\nFor example:\n4 Super Awesome Card\n"
                 "3 Less Awesome Card I Still Like\n1 Card That Is Situational",
                 20, y, 0.55f, CLR_TEXT, TOP_W - 40);
    }
    if (s.message) {
        C2D_DrawRectSolid(0, 176, 0.5f, TOP_W, 32, CLR_MAROON_DARK);
        drawTextCentered(s.message, TOP_W / 2, 192, 0.55f, CLR_TEXT);
    }
    C2D_DrawRectSolid(0, 214, 0.5f, TOP_W, SCREEN_H - 214, CLR_PANEL);
    drawTextCentered(s.deck ? "A: save   Y: name   X: text   B: cancel"
                            : "A: save and load   Y: name   X: text   R: clear   B: cancel",
                     TOP_W / 2, 227, 0.45f, CLR_GOLD_DARK);
}

void deckTextDrawBottom(void)
{
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    C2D_DrawRectSolid(MARGIN, TEXT_Y, 0.5f, BOTTOM_W - 2 * MARGIN, VIEW_H, CLR_FIELD);
    float y = TEXT_Y + 4 - floorf(s.scroll.position);
    for (const char *line = s.text; *line && y < TEXT_Y + VIEW_H; y += LINE_H) {
        size_t length = strcspn(line, "\n");
        char text[256];
        textCopy(text, sizeof text, line, length);
        if (text[0] && y > TEXT_Y - LINE_H)
            drawTextFit(text, MARGIN + 6, y + LINE_H / 2, 0.42f, text[0] == '#' ? CLR_PLACEHOLDER : CLR_FIELD_TEXT,
                        BOTTOM_W - 2 * MARGIN - 16);
        line += length + (line[length] == '\n');
    }
    if (!s.text[0] && !s.deck)
        drawTextFit("Tap here to enter the cards", MARGIN + 6, TEXT_Y + 12, 0.45f, CLR_PLACEHOLDER, BOTTOM_W - 40);
    float hidden = s.lines * LINE_H + 8 - VIEW_H;
    if (hidden > 0) {
        float bar = VIEW_H * VIEW_H / (hidden + VIEW_H);
        C2D_DrawRectSolid(BOTTOM_W - MARGIN - 3, TEXT_Y + (VIEW_H - bar) * fminf(1, s.scroll.position / hidden), 0.5f, 3,
                          bar, CLR_MAROON);
    }

    drawBackground(BOTTOM_W, 0, TEXT_Y); // over the lines that are scrolled away
    drawTitleBar(s.deck ? "Save Deck" : "Edit Deck");
    drawTextFit("Name", MARGIN, NAME_Y + NAME_H / 2, 0.48f, CLR_GOLD, NAME_X - MARGIN);
    C2D_DrawRectSolid(NAME_X, NAME_Y, 0.5f, BOTTOM_W - MARGIN - NAME_X, NAME_H, CLR_FIELD);
    drawTextFit(s.name, NAME_X + 6, NAME_Y + NAME_H / 2, 0.48f, CLR_FIELD_TEXT, BOTTOM_W - MARGIN - NAME_X - 12);

    drawBackground(BOTTOM_W, TEXT_Y + VIEW_H, SCREEN_H - TEXT_Y - VIEW_H);
    C2D_DrawRectSolid(0, BUTTONS_Y, 0.5f, BOTTOM_W, SCREEN_H - BUTTONS_Y, CLR_PANEL);
    static const char *const saving[] = {"Y: Name", "X: Text", "A: Save"};
    static const char *const editing[] = {"Y: Name", "X: Text", "R: Clear", "A: Save"};
    int count = buttonCount(), width = BOTTOM_W / count;
    for (int i = 0; i < count; i++)
        drawButton((s.deck ? saving : editing)[i], i * width + 1, BUTTONS_Y + 2, width - 2, SCREEN_H - BUTTONS_Y - 4, false);
    if (s.asking)
        drawQuestion(s.asking == CLEAR ? "Clear the deck text?" : "A deck with that name already exists. Overwrite?", NULL);
}
