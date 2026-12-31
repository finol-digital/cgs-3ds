// SPDX-License-Identifier: MIT

#include "play.h"

#include "decks.h"
#include "save.h"
#include "ui.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HAND_Y 174 // the hand is below, the table above
#define HAND_H (SCREEN_H - HAND_Y)
#define HAND_MARGIN 5
#define TABLE_CARD_W 36
#define TABLE_CARD_H 50
#define HAND_CARD_W 56
#define HAND_CARD_H 56
#define DRAG_DISTANCE 5
#define DOUBLE_TAP_FRAMES 24
#define ITEM_SIZE 30 // of dice and counters
#define ROLL_FRAMES 24
#define SAVE_FRAMES 90 // without input, before saving
#define HAND_IMAGES 48 // leaves half of the loaded images for the table
#define PRELOAD_IMAGES 16
#define MENU_ROW_H 38
#define MENU_X 25

typedef enum { NOTHING, STACK, HAND, ITEM } Place;

typedef struct {
    Place place;
    int index;
} Selection;

typedef enum { NO_MENU, MAIN_MENU, DECK_MENU } Menu;

enum { KEEP_PLAYING, ADD_DIE, ADD_COUNTER, DEAL_AGAIN, OTHER_DECK, LEAVE, MAIN_ROWS };
static const char *const s_mainRows[MAIN_ROWS] = {"Keep playing", "Add a die",      "Add a counter",
                                                  "Deal again",   "Other deck...", "Save and leave"};
static const int s_sides[] = {4, 6, 8, 10, 12, 20, 100};
#define SIDES (int)(sizeof s_sides / sizeof *s_sides)

static struct {
    const Game *game;
    Table table;
    float scale;        // pixels per inch on the table
    float viewX, viewY; // table position in the middle of the visible part
    float handW, handH; // card size in the hand
    Selection selected;

    u32 deck;   // decksId() of the one chosen by the player, or PACK_NONE for the starting decks
    char notice[96]; // shown until the next button or touch
    int rollFrames, rollItem;

    Menu menu;
    int menuRow;
    Scroll menuScroll;

    const char *deckFolder;
    DeckEntry decks[DECKS_MAX]; // to choose from
    int deckCount;

    char savePath[256];
    size_t savedLength; // what the file holds, to not write the same again
    u8 saved[SAVE_MAX_SIZE], saving[SAVE_MAX_SIZE];
    int idleFrames;
    bool saveFailed;

    // Touch. While dragging, the moved stack or item is selected, and a stack is the topmost one.
    bool touching, dragging;
    Selection touched;
    int startX, startY, touchX, touchY;
    float grabX, grabY; // from the touch to the center of the stack, in pixels
    int sinceTap;       // frames since the last tap
} s;

// --- Layout ---

static float screenX(float x)
{
    return BOTTOM_W / 2 + (x - s.viewX) * s.scale;
}

static float screenY(float y)
{
    return HAND_Y / 2 + (y - s.viewY) * s.scale;
}

static float tableX(float x)
{
    return (x - BOTTOM_W / 2) / s.scale + s.viewX;
}

static float tableY(float y)
{
    return (y - HAND_Y / 2) / s.scale + s.viewY;
}

static float clamp(float value, float low, float high)
{
    return fmaxf(low, fminf(high, value));
}

static void moveView(float x, float y)
{
    // Up to the edge of the mat, plus a little so that cards on the edge are fully visible.
    const TableLayout *layout = &s.table.layout;
    float margin = fmaxf(layout->cardWidth, layout->cardHeight) / 2 + 0.2f;
    float limitX = fmaxf(0, layout->matWidth / 2 + margin - BOTTOM_W / 2 / s.scale);
    float limitY = fmaxf(0, layout->matHeight / 2 + margin - HAND_Y / 2 / s.scale);
    s.viewX = clamp(x, -limitX, limitX);
    s.viewY = clamp(y, -limitY, limitY);
}

static float handSpacing(void)
{
    int count = s.table.handCount;
    float room = BOTTOM_W - 2 * HAND_MARGIN - s.handW;
    return count > 1 ? fminf(s.handW + 4, room / (count - 1)) : 0;
}

static float handX(int index)
{
    float width = handSpacing() * (s.table.handCount - 1) + s.handW;
    return (BOTTOM_W - width) / 2 + index * handSpacing();
}

static int handAt(float x)
{
    for (int i = s.table.handCount - 1; i >= 0; i--)
        if (x >= handX(i) && x < handX(i) + s.handW)
            return i;
    return -1;
}

// The index a card dropped into the hand gets.
static int handGap(float x)
{
    int index = 0;
    while (index < s.table.handCount && x > handX(index) + fminf(s.handW, handSpacing() ? handSpacing() : s.handW) / 2)
        index++;
    return index;
}

// --- Selection ---

static void selectStack(int stack)
{
    s.selected = (Selection){STACK, stack};
}

static void selectHand(int index)
{
    if (index >= s.table.handCount)
        index = s.table.handCount - 1;
    s.selected = index >= 0 ? (Selection){HAND, index} : (Selection){NOTHING, 0};
}

static int itemAt(float x, float y)
{
    for (int i = s.table.itemCount - 1; i >= 0; i--)
        if (fabsf(screenX(s.table.items[i].x) - x) <= ITEM_SIZE / 2 &&
            fabsf(screenY(s.table.items[i].y) - y) <= ITEM_SIZE / 2)
            return i;
    return -1;
}

static TableCard *selectedCard(void)
{
    if (s.selected.place == STACK)
        return &s.table.cards[s.table.stacks[s.selected.index].top];
    if (s.selected.place == HAND)
        return &s.table.cards[s.table.hand[s.selected.index]];
    return NULL;
}

static void selectionCenter(Selection selection, float *x, float *y)
{
    if (selection.place == HAND) {
        *x = handX(selection.index) + s.handW / 2;
        *y = HAND_Y + HAND_H / 2;
    } else if (selection.place == ITEM) {
        *x = screenX(s.table.items[selection.index].x);
        *y = fminf(screenY(s.table.items[selection.index].y), HAND_Y - 1);
    } else {
        *x = screenX(s.table.stacks[selection.index].x);
        *y = fminf(screenY(s.table.stacks[selection.index].y), HAND_Y - 1);
    }
}

// Selects the nearest card in the direction, preferring those straight ahead.
static void moveSelection(int dx, int dy)
{
    if (s.selected.place == NOTHING) {
        if (s.table.handCount > 0)
            selectHand(0);
        else if (s.table.stackCount > 0)
            selectStack(s.table.stackCount - 1);
    } else {
        float fromX, fromY, best = INFINITY;
        Selection next = s.selected;
        selectionCenter(s.selected, &fromX, &fromY);
        int stacks = s.table.stackCount, items = s.table.itemCount;
        for (int i = 0; i < stacks + items + s.table.handCount; i++) {
            Selection other = i < stacks           ? (Selection){STACK, i}
                              : i < stacks + items ? (Selection){ITEM, i - stacks}
                                                   : (Selection){HAND, i - stacks - items};
            // Left and right stay in the hand.
            if (dx && (other.place == HAND) != (s.selected.place == HAND))
                continue;
            float x, y;
            selectionCenter(other, &x, &y);
            float ahead = (x - fromX) * dx + (y - fromY) * dy;
            float aside = fabsf((x - fromX) * dy) + fabsf((y - fromY) * dx);
            if (ahead > 0.5f && ahead + 2 * aside < best) {
                best = ahead + 2 * aside;
                next = other;
            }
        }
        s.selected = next;
    }

    if (s.selected.place == STACK || s.selected.place == ITEM) {
        bool item = s.selected.place == ITEM;
        float x = item ? s.table.items[s.selected.index].x : s.table.stacks[s.selected.index].x;
        float y = item ? s.table.items[s.selected.index].y : s.table.stacks[s.selected.index].y;
        float roomX = BOTTOM_W / 2 / s.scale - s.table.layout.cardWidth;
        float roomY = HAND_Y / 2 / s.scale - s.table.layout.cardHeight / 2;
        moveView(clamp(s.viewX, x - roomX, x + roomX),
                 clamp(s.viewY, y - roomY, y + roomY));
    }
}

// --- Actions ---

static TableLayout gameLayout(void)
{
    const Game *game = s.game;
    return (TableLayout){game->cardWidth, game->cardHeight, game->matWidth, game->matHeight,
                         game->gridX,     game->gridY};
}

static void findDecks(void)
{
    s.deckCount = decksFind(s.game, s.deckFolder, s.decks);
}

static const char *loadFile(u32 id, Deck *deck, DeckMissing *missing)
{
    findDecks();
    for (int i = 0; i < s.deckCount; i++)
        if (decksId(&s.decks[i]) == id)
            return decksLoad(s.game, s.deckFolder, &s.decks[i], deck, missing);
    return "This deck is no longer on the SD card";
}

// Starts over with the deck, or with the starting decks if it is PACK_NONE. Returns NULL, or a
// message; the table is unchanged then.
static const char *deal(u32 deck)
{
    const Game *game = s.game;
    static Deck chosen;
    static DeckMissing missing;
    bool isFile = deck != PACK_NONE && (deck & SAVE_PLAYER_DECK);
    int count = deck == PACK_NONE ? game->startDeckCount : 1, total = 0;
    const u32 *decks = deck == PACK_NONE ? game->startDecks : &deck;
    if (count == 0)
        return "This game has no starting deck";
    if (isFile) {
        const char *error = loadFile(deck, &chosen, &missing);
        if (error)
            return error;
    }
    for (int i = 0; i < count; i++) {
        int size = isFile ? chosen.count : tableDeckSize(&game->pack, decks[i]);
        total += size;
        if (size == 0 || total > TABLE_MAX_CARDS)
            return "This deck is empty or too large";
    }
    if (isFile && (missing.count > 0 || missing.excess > 0))
        snprintf(s.notice, sizeof s.notice, "%d cards of this deck are missing, and %d did not fit", missing.count,
                 missing.excess);

#ifdef SELFTEST
    u64 seed = 1;
#else
    u64 seed = svcGetSystemTick() ^ osGetTime() << 32;
#endif
    TableLayout layout = gameLayout();
    tableClear(&s.table, &layout, seed);
    s.deck = deck;
    s.rollFrames = 0;
    moveView(0, 0);

    // From the top left corner of the view, in rows as wide as the view or the mat.
    float left = fmaxf(tableX(0) + layout.cardWidth / 2 + 0.4f, -layout.matWidth / 2);
    float right = fminf(tableX(BOTTOM_W) - layout.cardWidth / 2, layout.matWidth / 2);
    float x = left, y = fmaxf(tableY(0) + layout.cardHeight / 2 + 0.4f, -layout.matHeight / 2);
    for (int i = 0; i < count; i++) {
        if (x > right) {
            x = left;
            y += layout.cardHeight + layout.gridY;
        }
        float gridX = ceilf(x / layout.gridX) * layout.gridX;
        float gridY = fminf(ceilf(y / layout.gridY) * layout.gridY, layout.matHeight / 2);
        int stack = isFile ? tableAddCards(&s.table, chosen.cards, chosen.count, gridX, gridY)
                           : tableAddDeck(&s.table, &game->pack, decks[i], gridX, gridY);
        tableShuffle(&s.table, stack);
        x += layout.cardWidth + 2 * layout.gridX;
    }
    // Leave at least one card, so that there is a deck to draw from.
    for (int i = 0; i < game->startHand && s.table.stacks[0].count > 1; i++)
        tableDraw(&s.table, 0, s.table.handCount);
    if (game->startPoints > 0)
        tableAddItem(&s.table, 0, game->startPoints, tableX(BOTTOM_W - ITEM_SIZE), tableY(ITEM_SIZE));
    selectStack(0);
    s.sinceTap = DOUBLE_TAP_FRAMES;
    return NULL;
}

const char *playStart(const Game *game, const char *savePath, const char *deckFolder)
{
    memset(&s, 0, sizeof s);
    s.game = game;
    s.deckFolder = deckFolder;
    s.sinceTap = DOUBLE_TAP_FRAMES;
    snprintf(s.savePath, sizeof s.savePath, "%s", savePath);
    s.scale = fminf(TABLE_CARD_W / game->cardWidth, TABLE_CARD_H / game->cardHeight);
    float handScale = fminf(HAND_CARD_W / game->cardWidth, HAND_CARD_H / game->cardHeight);
    s.handW = roundf(game->cardWidth * handScale);
    s.handH = roundf(game->cardHeight * handScale);

    TableLayout layout = gameLayout();
    SaveView view;
    tableClear(&s.table, &layout, 0);
    if (saveRead(savePath, &s.table, &view, &game->pack, s.saving)) {
        s.deck = view.deck;
        moveView(view.viewX, view.viewY);
        return NULL;
    }
    if (game->startDeckCount == 0) {
        // Choose one of the player's.
        findDecks();
        if (s.deckCount == 0)
            return "This game has no deck. Press X to make one.";
        tableClear(&s.table, &layout, 0);
        s.deck = PACK_NONE;
        s.menu = DECK_MENU;
        return NULL;
    }
    const char *error = deal(PACK_NONE);
    if (!error && saveExists(savePath))
        snprintf(s.notice, sizeof s.notice, "The saved game does not fit this version of the game pack");
    return error;
}

bool playSave(void)
{
    SaveView view = {s.deck, s.viewX, s.viewY};
    size_t length = saveEncode(&s.table, &view, &s.game->pack, s.saving);
    if (length == s.savedLength && memcmp(s.saving, s.saved, length) == 0)
        return true;
    if (!saveWrite(s.savePath, s.saving, length)) {
        snprintf(s.notice, sizeof s.notice, "The game could not be saved to the SD card");
        return false;
    }
    memcpy(s.saved, s.saving, length);
    s.savedLength = length;
    return true;
}

// Finds a place for a die or counter that covers no other, starting in the middle of the view.
static void addItem(int sides, int value)
{
    const int step = ITEM_SIZE + 6, columns = 7;
    float x = 0, y = 0;
    for (int i = 0; i < TABLE_MAX_ITEMS; i++) {
        int column = i % columns; // 0, 1, -1, 2, -2, ...
        x = BOTTOM_W / 2 + (column + 1) / 2 * (column % 2 ? step : -step);
        y = HAND_Y / 2 + (i / columns - 1) * step;
        if (itemAt(x, y) < 0)
            break;
    }
    int item = tableAddItem(&s.table, sides, value, tableX(x), tableY(y));
    if (item >= 0)
        s.selected = (Selection){ITEM, item};
    else
        snprintf(s.notice, sizeof s.notice, "There is no room for more dice and counters");
}

static void roll(int item)
{
    tableRoll(&s.table, item);
    s.rollItem = item;
    s.rollFrames = ROLL_FRAMES;
}

// Finds a place for a card from the hand that covers no other card, in reading order.
static void findSpace(float *x, float *y)
{
    const TableLayout *layout = &s.table.layout;
    float left = tableX(0) + layout->cardWidth / 2, right = tableX(BOTTOM_W) - layout->cardWidth / 2;
    float top = tableY(0) + layout->cardHeight / 2, bottom = tableY(HAND_Y) - layout->cardHeight / 2;
    float limitX = layout->matWidth / 2, limitY = layout->matHeight / 2;
    for (*y = ceilf(fmaxf(top, -limitY) / layout->gridY) * layout->gridY; *y <= fminf(bottom, limitY);
         *y += layout->gridY)
        for (*x = ceilf(fmaxf(left, -limitX) / layout->gridX) * layout->gridX; *x <= fminf(right, limitX);
             *x += layout->gridX) {
            bool free = true;
            for (int i = 0; i < s.table.stackCount && free; i++) {
                const TableStack *stack = &s.table.stacks[i];
                bool turned = fabsf(sinf(C3D_AngleFromDegrees(stack->rotation))) > 0.5f;
                float width = turned ? layout->cardHeight : layout->cardWidth;
                float height = turned ? layout->cardWidth : layout->cardHeight;
                free = fabsf(stack->x - *x) >= (width + layout->cardWidth) / 2 ||
                       fabsf(stack->y - *y) >= (height + layout->cardHeight) / 2;
            }
            if (free)
                return;
        }
    *x = s.viewX;
    *y = s.viewY;
}

static void playFromHand(int index, bool faceUp)
{
    float x, y;
    findSpace(&x, &y);
    tableDrop(&s.table, tablePlay(&s.table, index, faceUp, x, y));
    selectHand(index); // the next card, so that several can be played in a row
}

static void drawFrom(int stack)
{
    bool last = s.table.stacks[stack].count == 1;
    tableDraw(&s.table, stack, s.table.handCount);
    if (last)
        selectHand(s.table.handCount - 1);
}

static void actOnItem(const Input *input)
{
    int index = s.selected.index, sides = s.table.items[index].sides;
    if (input->down & KEY_X) {
        tableRemoveItem(&s.table, index);
        s.rollFrames = 0;
        s.selected = (Selection){NOTHING, 0};
    } else if (sides > 0) {
        if (input->down & KEY_A) {
            roll(index);
        } else if (input->down & KEY_Y) {
            int next = 0;
            while (next < SIDES && s_sides[next] <= sides)
                next++;
            tableSetSides(&s.table, index, s_sides[next % SIDES]);
            s.rollFrames = 0;
        }
    } else {
        // Holding a button keeps counting.
        int step = input->held & KEY_L ? 10 : 1;
        if (input->repeat & KEY_A)
            tableCount(&s.table, index, step);
        else if (input->repeat & KEY_Y)
            tableCount(&s.table, index, -step);
    }
}

static void actOnSelected(const Input *input)
{
    int index = s.selected.index;
    if (s.selected.place == ITEM) {
        actOnItem(input);
        return;
    }
    if (s.selected.place == HAND) {
        if (input->down & KEY_A)
            playFromHand(index, true);
        else if (input->down & KEY_Y)
            playFromHand(index, false);
    } else if (s.selected.place == STACK) {
        if (input->down & KEY_A)
            drawFrom(index);
        else if (input->down & KEY_Y)
            (input->held & KEY_L ? tableTurnOver : tableFlipTop)(&s.table, index);
        else if (input->down & KEY_X)
            tableRotate(&s.table, index, s.game->rotation);
        else if (input->down & KEY_R)
            tableShuffle(&s.table, index);
    }
}

// --- Touch ---

static void startDrag(bool wholeStack)
{
    int index = s.touched.index;
    if (s.touched.place == ITEM) {
        s.grabX = screenX(s.table.items[index].x) - s.startX;
        s.grabY = screenY(s.table.items[index].y) - s.startY;
        s.dragging = true;
        s.selected = s.touched;
        return;
    }
    if (s.touched.place == HAND) {
        // Hand cards are larger, so just center the card on the stylus.
        index = tablePlay(&s.table, index, true, tableX(s.touchX), tableY(s.touchY));
        s.grabX = s.grabY = 0;
    } else {
        s.grabX = screenX(s.table.stacks[index].x) - s.startX;
        s.grabY = screenY(s.table.stacks[index].y) - s.startY;
        index = (wholeStack ? tableRaise : tableSplitTop)(&s.table, index);
    }
    s.dragging = true;
    selectStack(index);
}

static void endDrag(void)
{
    int stack = s.table.stackCount - 1;
    s.dragging = false;
    if (s.selected.place == ITEM)
        return;
    if (s.touchY >= HAND_Y) {
        int index = handGap(s.touchX);
        tableTakeAll(&s.table, stack, index);
        selectHand(index);
    } else {
        selectStack(tableDrop(&s.table, stack));
    }
}

static void tap(void)
{
    bool again = s.sinceTap < DOUBLE_TAP_FRAMES && s.touched.place == s.selected.place &&
                 s.touched.index == s.selected.index;
    s.selected = s.touched;
    s.sinceTap = again ? DOUBLE_TAP_FRAMES : 0;
    if (again && s.selected.place == ITEM && s.table.items[s.selected.index].sides > 0)
        roll(s.selected.index);
    if (!again || s.selected.place != STACK)
        return;
    if (s.game->rotateByDefault)
        tableRotate(&s.table, s.selected.index, s.game->rotation);
    else
        tableFlipTop(&s.table, s.selected.index);
}

static void updateTouch(const Input *input)
{
    if (s.sinceTap < DOUBLE_TAP_FRAMES)
        s.sinceTap++;
    if (input->down & KEY_TOUCH) {
        s.touching = true;
        s.startX = s.touchX = input->touch.px;
        s.startY = s.touchY = input->touch.py;
        Place place = HAND;
        int index = handAt(s.startX);
        if (s.startY < HAND_Y) {
            place = ITEM;
            index = itemAt(s.startX, s.startY);
            if (index < 0) {
                place = STACK;
                index = tableStackAt(&s.table, tableX(s.startX), tableY(s.startY));
            }
        }
        s.touched = index < 0 ? (Selection){NOTHING, 0} : (Selection){place, index};
    } else if (s.touching && (input->held & KEY_TOUCH)) {
        s.touchX = input->touch.px;
        s.touchY = input->touch.py;
        if (!s.dragging && s.touched.place != NOTHING &&
            (abs(s.touchX - s.startX) > DRAG_DISTANCE || abs(s.touchY - s.startY) > DRAG_DISTANCE))
            startDrag(input->held & KEY_L);
    } else if (s.touching) {
        s.touching = false;
        if (s.dragging)
            endDrag();
        else if (abs(s.touchX - s.startX) <= DRAG_DISTANCE && abs(s.touchY - s.startY) <= DRAG_DISTANCE)
            tap();
    }

    if (s.dragging && s.selected.place == ITEM) {
        tableMoveItem(&s.table, s.selected.index, tableX(s.touchX + s.grabX),
                      tableY(fminf(s.touchY + s.grabY, HAND_Y - ITEM_SIZE / 2)));
    } else if (s.dragging) {
        // Every frame, as the Circle Pad may move the table underneath.
        TableStack *stack = &s.table.stacks[s.table.stackCount - 1];
        stack->x = tableX(s.touchX + s.grabX);
        stack->y = tableY(s.touchY + s.grabY);
    }
}

// --- Menus ---

static int menuRows(void)
{
    return s.menu == DECK_MENU ? s.deckCount : MAIN_ROWS;
}

static const char *menuText(int row)
{
    return s.menu == DECK_MENU ? decksTitle(s.game, &s.decks[row]) : s_mainRows[row];
}

// Centered if it is short.
static float menuTop(void)
{
    return fmaxf(0, floorf((SCREEN_H - menuRows() * MENU_ROW_H) / 2.0f));
}

static void openMenu(Menu menu)
{
    s.menu = menu;
    s.menuRow = 0;
    s.menuScroll = (Scroll){0};
}

// Returns false when the player leaves.
static bool chooseRow(int row)
{
    const char *error = NULL;
    if (s.menu == DECK_MENU) {
        error = deal(decksId(&s.decks[row]));
    } else {
        switch (row) {
        case ADD_DIE: addItem(6, 6); break;
        case ADD_COUNTER: addItem(0, 0); break;
        case DEAL_AGAIN: error = deal(s.deck); break;
        case OTHER_DECK:
            findDecks();
            openMenu(DECK_MENU);
            return true;
        case LEAVE:
            // If saving fails, say so once before leaving anyway.
            if (playSave() || s.saveFailed)
                return false;
            s.saveFailed = true;
            break;
        }
    }
    if (error)
        snprintf(s.notice, sizeof s.notice, "%s", error);
    s.menu = NO_MENU;
    return true;
}

static bool updateMenu(const Input *input)
{
    int before = s.menuRow, rows = menuRows();
    if ((input->repeat & KEY_DOWN) && s.menuRow + 1 < rows)
        s.menuRow++;
    if ((input->repeat & KEY_UP) && s.menuRow > 0)
        s.menuRow--;
    if (s.menuRow != before)
        scrollShow(&s.menuScroll, s.menuRow * MENU_ROW_H, MENU_ROW_H, SCREEN_H);

    bool choose = input->down & KEY_A;
    if (scrollTouch(&s.menuScroll, input, rows * MENU_ROW_H - SCREEN_H)) {
        float y = s.menuScroll.startY - menuTop() + s.menuScroll.position;
        if (y >= 0 && y < rows * MENU_ROW_H && s.menuScroll.startX >= MENU_X &&
            s.menuScroll.startX < BOTTOM_W - MENU_X) {
            s.menuRow = y / MENU_ROW_H;
            choose = true;
        }
    }
    if (input->down & KEY_START)
        s.menu = NO_MENU;
    else if (input->down & KEY_B)
        s.menu == DECK_MENU ? openMenu(MAIN_MENU) : (void)(s.menu = NO_MENU);
    else if (choose && rows > 0)
        return chooseRow(s.menuRow);
    return true;
}

bool playUpdate(const Input *input)
{
    if (input->down)
        s.notice[0] = '\0';
    if (s.rollFrames > 0)
        s.rollFrames--;
    // Writing takes longer than a frame, so wait for a moment in which nothing moves.
    s.idleFrames = input->held || input->down || abs(input->circle.dx) > 20 || abs(input->circle.dy) > 20
                       ? 0
                       : s.idleFrames + 1;
    if (s.idleFrames == SAVE_FRAMES)
        playSave();

    if (s.menu)
        return updateMenu(input);

    float dx = abs(input->circle.dx) > 20 ? input->circle.dx / 25.0f : 0;
    float dy = abs(input->circle.dy) > 20 ? input->circle.dy / 25.0f : 0;
    if (dx != 0 || dy != 0)
        moveView(s.viewX + dx / s.scale, s.viewY - dy / s.scale);

    updateTouch(input);
    if (s.touching)
        return true; // buttons wait, so that the touched card stays the one that moves

    if (input->down & (KEY_B | KEY_START)) {
        openMenu(MAIN_MENU);
    } else if (input->repeat & (KEY_DLEFT | KEY_DRIGHT)) {
        moveSelection(input->repeat & KEY_DLEFT ? -1 : 1, 0);
    } else if (input->repeat & (KEY_DUP | KEY_DDOWN)) {
        moveSelection(0, input->repeat & KEY_DUP ? -1 : 1);
    } else {
        actOnSelected(input);
    }
    return true;
}

// --- Drawing ---

static u32 backOf(const TableCard *card)
{
    const Pack *pack = &s.game->pack;
    u32 back = pack->cards[card->card].back;
    return back == PACK_NONE ? s.game->cardBack : pack->backs[back].image;
}

static u32 frontOf(const TableCard *card)
{
    return s.game->pack.cards[card->card].image;
}

static void drawRotatedRect(float x, float y, float width, float height, float degrees, u32 color)
{
    C3D_Mtx view;
    C2D_ViewSave(&view);
    C2D_ViewTranslate(x, y);
    C2D_ViewRotateDegrees(degrees);
    C2D_DrawRectSolid(-width / 2, -height / 2, 0.5f, width, height, color);
    C2D_ViewRestore(&view);
}

// Its bottom right corner is at the given point.
static void drawBadge(int number, float right, float bottom)
{
    char text[8];
    snprintf(text, sizeof text, "%d", number);
    float width = 5 + 7 * strlen(text);
    C2D_DrawRectSolid(right - width, bottom - 14, 0.5f, width, 14, C2D_Color32(0, 0, 0, 0xC0));
    drawText(text, right - width + 3, bottom - 14, 0.45f, CLR_TEXT, 0);
}

static void drawStack(int index, bool selected)
{
    const TableStack *stack = &s.table.stacks[index];
    const TableCard *top = &s.table.cards[stack->top];
    float width = roundf(s.table.layout.cardWidth * s.scale), height = roundf(s.table.layout.cardHeight * s.scale);
    // Whole pixels, so that cards look sharp and do not shimmer.
    float x = floorf(screenX(stack->x) - width / 2) + width / 2;
    float y = floorf(screenY(stack->y) - height / 2) + height / 2;
    float reach = width + height;
    if (x < -reach || x > BOTTOM_W + reach || y < -reach || y > SCREEN_H + reach)
        return;

    // The edges of up to two cards underneath.
    for (int i = stack->count > 3 ? 2 : stack->count > 1 ? 1 : 0; i > 0; i--)
        drawRotatedRect(x + i * 2, y + i * 2, width, height, stack->rotation,
                        i == 1 ? COLOR(0xD0, 0xD0, 0xD0) : COLOR(0x90, 0x90, 0x90));
    drawRotatedRect(x, y, width + (selected ? 6 : 2), height + (selected ? 6 : 2), stack->rotation,
                    selected ? CLR_SELECTED : COLOR(0x20, 0x20, 0x20));
    u32 image = top->faceUp ? frontOf(top) : backOf(top);
    if (!drawImageRotated(image, IMAGE_THUMB, x, y, width, height, stack->rotation))
        drawRotatedRect(x, y, width, height, stack->rotation, CLR_BLANK);
    if (stack->count > 1)
        drawBadge(stack->count, x + s.table.layout.cardWidth * s.scale / 2, y + s.table.layout.cardHeight * s.scale / 2);

    // Have the other side ready for when the card is flipped or drawn, but leave room for others.
    C2D_Image ignored;
    if (!top->faceUp && (selected || index < PRELOAD_IMAGES))
        imageGet(frontOf(top), IMAGE_THUMB, &ignored);
}

static void drawItem(int index)
{
    const TableItem *item = &s.table.items[index];
    bool selected = s.selected.place == ITEM && s.selected.index == index;
    float x = floorf(screenX(item->x)), y = floorf(screenY(item->y)), half = ITEM_SIZE / 2;
    int value = item->value;
    if (s.rollFrames > 0 && s.rollItem == index)
        value = 1 + (s.rollFrames / 4 * 7 + item->value) % item->sides;
    u32 border = selected ? CLR_SELECTED : COLOR(0x20, 0x20, 0x20);
    u32 color = item->sides ? COLOR(0xFA, 0xFA, 0xFA) : COLOR(0x15, 0x65, 0xC0);
    if (item->sides) {
        C2D_DrawRectSolid(x - half, y - half, 0.5f, ITEM_SIZE, ITEM_SIZE, border);
        C2D_DrawRectSolid(x - half + 2, y - half + 2, 0.5f, ITEM_SIZE - 4, ITEM_SIZE - 4, color);
    } else {
        C2D_DrawCircleSolid(x, y, 0.5f, half + 1, border);
        C2D_DrawCircleSolid(x, y, 0.5f, half - 1, color);
    }

    if (item->sides == 6) {
        // Bits of a 3x3 grid of pips, from the top left.
        static const u16 pips[] = {0x010, 0x101, 0x111, 0x145, 0x155, 0x16D};
        for (int i = 0; i < 9; i++)
            if (pips[value - 1] >> i & 1)
                C2D_DrawCircleSolid(x + (i % 3 - 1) * 7, y + (i / 3 - 1) * 7, 0.5f, 2.8f, COLOR(0, 0, 0));
        return;
    }
    char text[8];
    snprintf(text, sizeof text, "%d", value);
    float size = strlen(text) > 3 ? 0.4f : 0.55f;
    drawTextCentered(text, x, item->sides ? y - 4 : y, size, item->sides ? COLOR(0, 0, 0) : CLR_TEXT);
    if (item->sides) {
        snprintf(text, sizeof text, "d%d", item->sides);
        drawTextCentered(text, x, y + 8, 0.35f, COLOR(0x60, 0x60, 0x60));
    }
}

static void drawHand(void)
{
    C2D_DrawRectSolid(0, HAND_Y, 0.5f, BOTTOM_W, HAND_H, CLR_BAR);
    float y = HAND_Y + floorf((HAND_H - s.handH) / 2);
    if (s.table.handCount == 0 && !(s.dragging && s.selected.place == STACK))
        drawText("Drag cards here to hold them", 70, HAND_Y + 24, 0.5f, CLR_DIM, 0);
    // More images than can be loaded would keep replacing each other, so show those near the
    // selected card.
    int middle = s.selected.place == HAND ? s.selected.index : s.table.handCount / 2;
    int first = clamp(middle - HAND_IMAGES / 2, 0, fmaxf(0, s.table.handCount - HAND_IMAGES));
    for (int i = 0; i < s.table.handCount; i++) {
        float x = floorf(handX(i));
        bool selected = s.selected.place == HAND && s.selected.index == i;
        float lift = selected ? 3 : 0, border = selected ? 2 : 1;
        C2D_DrawRectSolid(x - border, y - lift - border, 0.5f, s.handW + 2 * border, s.handH + 2 * border,
                          selected ? CLR_SELECTED : COLOR(0x20, 0x20, 0x20));
        if (i < first || i >= first + HAND_IMAGES ||
            !drawImage(frontOf(&s.table.cards[s.table.hand[i]]), IMAGE_THUMB, x, y - lift, s.handW, s.handH))
            C2D_DrawRectSolid(x, y - lift, 0.5f, s.handW, s.handH, CLR_BLANK);
    }
    if (s.dragging && s.selected.place == STACK && s.touchY >= HAND_Y) {
        // Where the card will go.
        int gap = handGap(s.touchX);
        float x = s.table.handCount == 0 ? BOTTOM_W / 2
                  : gap < s.table.handCount ? handX(gap) - 2
                                            : handX(gap - 1) + s.handW + 2;
        C2D_DrawRectSolid(x - 1, HAND_Y + 2, 0.5f, 3, HAND_H - 4, CLR_SELECTED);
    }
}

static void drawMenu(void)
{
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, C2D_Color32(0, 0, 0, 0xA0));
    for (int i = 0; i < menuRows(); i++) {
        float y = floorf(menuTop() + i * MENU_ROW_H - s.menuScroll.position);
        if (y < -MENU_ROW_H || y > SCREEN_H)
            continue;
        bool selected = i == s.menuRow;
        C2D_DrawRectSolid(MENU_X, y + 2, 0.5f, BOTTOM_W - 2 * MENU_X, MENU_ROW_H - 4,
                          selected ? CLR_SELECTED : CLR_BLANK);
        // Long deck names are cut off at the end.
        char text[50];
        snprintf(text, sizeof text, "%s", menuText(i));
        float size = strlen(text) > 26 ? 0.42f : 0.55f;
        drawText(text, MENU_X + 12, y + (size < 0.5f ? 12 : 10), size, selected ? COLOR(0, 0, 0) : CLR_TEXT, 0);
    }
}

void playDrawBottom(void)
{
    const TableLayout *layout = &s.table.layout;
    float margin = fmaxf(layout->cardWidth, layout->cardHeight) / 2 + 0.1f;
    float left = screenX(-layout->matWidth / 2 - margin), right = screenX(layout->matWidth / 2 + margin);
    float top = screenY(-layout->matHeight / 2 - margin), bottom = screenY(layout->matHeight / 2 + margin);
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, CLR_BAR);
    C2D_DrawRectSolid(left, top, 0.5f, right - left, bottom - top, CLR_TABLE);

    int moving = s.dragging && s.selected.place == STACK ? s.table.stackCount - 1 : -1;
    int target = moving >= 0 && s.touchY < HAND_Y ? tableDropTarget(&s.table, moving) : -1;
    for (int i = 0; i < s.table.stackCount; i++)
        if (i != moving)
            drawStack(i, target == i || (moving < 0 && s.selected.place == STACK && s.selected.index == i));
    for (int i = 0; i < s.table.itemCount; i++)
        drawItem(i);
    drawHand();
    if (moving >= 0)
        drawStack(moving, false);
    if (s.menu)
        drawMenu();
}

static void drawItemTop(const TableItem *item)
{
    char text[32];
    bool rolling = s.rollFrames > 0 && s.rollItem == s.selected.index;
    if (item->sides)
        snprintf(text, sizeof text, "Die with %d sides", item->sides);
    else
        snprintf(text, sizeof text, "Counter");
    drawText(text, 20, 16, 0.7f, CLR_TEXT, 0);
    snprintf(text, sizeof text, "%d", item->value);
    drawTextCentered(rolling ? "..." : text, TOP_W / 2, 110, 2.6f, CLR_TEXT);
    drawText(item->sides ? "A or double tap: roll   Y: change sides\nX: remove   B: menu"
                         : "A: add 1   Y: subtract 1   Hold L: by 10\nX: remove   B: menu",
             20, 196, 0.5f, CLR_DIM, 0);
}

static void drawSelectionTop(void)
{
    if (s.selected.place == ITEM) {
        drawItemTop(&s.table.items[s.selected.index]);
        return;
    }
    const TableCard *card = selectedCard();
    if (!card) {
        drawText(s.game->name, 20, 20, 0.7f, CLR_TEXT, TOP_W - 40);
        drawText("Tap a card to see it here.\nDrag cards to move them.", 20, 70, 0.6f, CLR_TEXT, 0);
        drawText("Circle Pad: move the table   B: menu, dice, decks", 20, 212, 0.5f, CLR_DIM, 0);
        return;
    }

    float scale = fminf(232 / s.game->cardWidth, 232 / s.game->cardHeight);
    float width = roundf(s.game->cardWidth * scale), height = roundf(s.game->cardHeight * scale);
    float y = floorf((SCREEN_H - height) / 2);
    u32 image = card->faceUp ? frontOf(card) : backOf(card);
    if (!drawImage(image, IMAGE_ZOOM, 4, y, width, height) && !drawImage(image, IMAGE_THUMB, 4, y, width, height))
        C2D_DrawRectSolid(4, y, 0.5f, width, height, CLR_BLANK);

    float textX = 4 + width + 12;
    int count = s.selected.place == STACK ? s.table.stacks[s.selected.index].count : 1;
    if (card->faceUp)
        drawCardDetails(s.game, &s.game->pack.cards[card->card], textX, count > 1 ? 122 : 165);
    else
        drawText("Face down", textX, 8, 0.65f, CLR_TEXT, 0);
    if (count > 1) {
        char text[32];
        snprintf(text, sizeof text, "%d cards in this stack", count);
        drawText(text, textX, card->faceUp ? 146 : 34, 0.45f, CLR_SELECTED, 0);
    }

    const char *help;
    if (s.selected.place == HAND)
        help = "A: play\nY: play face down\nD-pad: select  B: menu";
    else if (count > 1)
        help = "A: draw  R: shuffle\nY: flip top card  X: rotate\nHold L + drag: move all\n"
               "Hold L + Y: turn all over\nB: menu";
    else
        help = "A: take into hand\nY: flip  X: rotate\nD-pad: select  B: menu";
    drawText(help, textX, count > 1 ? 168 : 194, 0.42f, CLR_DIM, 0);
}

void playDrawTop(void)
{
    drawSelectionTop();
    if (s.notice[0]) {
        C2D_DrawRectSolid(0, 0, 0.5f, TOP_W, 24, C2D_Color32(0, 0, 0, 0xD0));
        drawText(s.notice, 8, 4, 0.5f, CLR_SELECTED, 0);
    }
}
