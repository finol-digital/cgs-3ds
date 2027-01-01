// SPDX-License-Identifier: MIT

#include "play.h"

#include "deckload.h"
#include "decktext.h"
#include "explorer.h"
#include "online.h"
#include "playview.h"
#include "settings.h"
#include "text.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DRAG_DISTANCE 5
#define DOUBLE_TAP_FRAMES 24
#define HOLD_FRAMES 30 // half a second, as in CGS
#define SAVE_FRAMES 90 // without input, before saving
#define TURN_SNAP 6    // degrees
#define SHOULDERS (KEY_L | KEY_R)
#define REST_FRAMES 10 // that the Circle Pad is let go before what it moved is put down
#define CPAD_KEYS (KEY_CPAD_LEFT | KEY_CPAD_RIGHT | KEY_CPAD_UP | KEY_CPAD_DOWN)

// What can be done, by buttons in the bar, in lists or in the menu
enum {
    DRAW, DEAL, VIEW, FLIP, FLIP_ALL, SHUFFLE, ROTATE, TAP, MOVE, MOVE_ALL, SAVE_DECK, DELETE, PLAY, PLAY_DOWN,
    ROLL, VALUE, SIDES, COLOR, PLUS, MINUS,
    POINTS_DOWN, POINTS, POINTS_UP, SEARCH, DECKS,
    CHOOSE_DECK, ADD_DIE, ADD_COUNTER, ADD_HAND, REMOVE_HAND, ROLL_ALL, RESET_VIEW, SETTINGS, HELP, RESTART, LEAVE, KEEP_PLAYING,
};

enum { SET_START, SET_STACK, SET_VIEW, SET_OVERLAP, SET_SIZE, SET_ROLL, SET_SHAKE, SET_SIDES, SET_ACTIONS, SET_NAME, SET_RULES };

typedef enum { NO_DIALOG, LIST, QUESTION, DEALING, LOADING, SAVING, SEARCHING, HELPING } Dialog;
typedef enum { FOR_ACTION, FOR_START, FOR_MOVE, FOR_DECK, FOR_COLOR, FOR_SETTINGS } Purpose; // of the list
typedef enum { ASK_PLAY, ASK_SHUFFLE, ASK_DELETE, ASK_REMOVE_HAND, ASK_ROLL, ASK_RESTART, ASK_LEAVE, ASK_SHARE } Asking;

static struct {
    const char *deckFolder;
    Search search; // for its reprints, and the cards that start in play

    Dialog dialog;
    List list;
    Purpose purpose;
    TablePlace targets[LIST_MAX]; // of the list to move to. Stacks have their id instead of the index
    bool movingAll;               // the stack, not just a card
    Asking asking;
    char question[256];
    int dealCount;
    int zone; // whose dice to roll
    Deck deck; // that is loaded or saved
    Setup setups[GAME_MAX_START_DECKS]; // of the decks that were just loaded
    int setupCount;

    char savePath[256];
    size_t savedLength; // what the file holds, to not write the same again
    u8 saved[SAVE_MAX_SIZE], saving[SAVE_MAX_SIZE];
    int idleFrames;
    bool saveFailed, leaving;

    // Multiplayer
    bool waiting; // for the deck of the host, to share it
    bool secret;  // what is dragged comes from a hand, and others must not see it before it is let go

    // Touch
    enum { NO_TOUCH, TOUCHING, DRAGGING, PANNING, SCROLLING } touch;
    Area area;
    Selection touched;
    int startX, startY;
    float grabX, grabY; // from the touch to the center of the stack, in pixels
    int heldFrames, sinceTap; // frames since the last tap

    // Circle Pad
    bool turning; // the view
    Selection turned; // what it is turning instead
    float steerX, steerY; // where what it moves is on the table
    int restFrames;

    u32 tapping; // L or R, if it is held and has not been used together with anything else
} s;

#define table (&g_play.table)
#define NOTICE(...) snprintf(g_play.notice, sizeof g_play.notice, __VA_ARGS__)

// --- Dialogs ---

static void ask(Asking asking, const char *text)
{
    s.asking = asking;
    s.dialog = QUESTION;
    textCopy(s.question, sizeof s.question, text, strlen(text));
}

static void openList(Purpose purpose, const char *title, int columns)
{
    listStart(&s.list, title, columns);
    s.purpose = purpose;
    s.dialog = LIST;
}

static const char *stackTitle(int stack)
{
    static char text[TABLE_NAME + 16];
    const char *name = tableName(table, stack);
    snprintf(text, sizeof text, "%s (%d)", *name ? name : "Stack", table->stacks[stack].count);
    return text;
}

static const char *cardName(TablePlace place)
{
    const TableCard *card = &table->cards[tableCardAt(table, place)];
    return card->faceUp || g_play.selected.place == VIEWED ? packCardName(&g_play.game->pack, &g_play.game->pack.cards[card->card]) : "this card";
}

static void openDeal(int count)
{
    int deck = tableDeck(table);
    if (deck < 0) {
        NOTICE("There are no cards to draw");
        return;
    }
    s.dealCount = count < table->stacks[deck].count ? count : table->stacks[deck].count;
    s.dialog = DEALING;
}

// --- Loading decks ---

static bool handsEmpty(void)
{
    for (int i = 0; i < table->handCount; i++)
        if (table->hands[i].count > 0)
            return false;
    return true;
}

static void offerHand(void)
{
    if (g_play.game->startHand > 0 && handsEmpty() && tableDeck(table) >= 0)
        openDeal(g_play.game->startHand);
}

// Asks whether to play the cards that start in play, and then how many to deal.
static void afterLoading(void)
{
    char text[sizeof s.question] = "Play ";
    int count = 0;
    for (int i = 0; i < s.setupCount; i++)
        for (int p = 0; p < s.setups[i].playCount; p++) {
            const Pack *pack = &g_play.game->pack;
            const char *name = packCardName(pack, &pack->cards[s.setups[i].plays[p].card]);
            size_t length = strlen(text);
            if (length + strlen(name) + 8 < sizeof text)
                snprintf(text + length, sizeof text - length, "%s'%s'", count > 0 ? ", " : "", name);
            count++;
        }
    if (count > 0) {
        strcat(text, "?");
        ask(ASK_PLAY, text);
    } else {
        offerHand();
    }
}

static bool addDeck(const DeckMissing *missing)
{
    if (missing->count > 0)
        NOTICE("This game does not have %d of the cards of this deck", missing->count);
    else if (missing->excess > 0)
        NOTICE("%d cards of this deck did not fit", missing->excess);
    Setup *setup = &s.setups[s.setupCount];
    if (!setupDeck(setup, table, g_play.game, &s.search, &s.deck, playVisible())) {
        NOTICE(s.deck.count == 0 ? "This deck is empty" : "The table has no room for so many cards");
        return false;
    }
    s.setupCount++;
    s.waiting = false; // for another one
    int stack = tableDeck(table);
    playSelectStack(stack);
    playShow(table->stacks[stack].x, table->stacks[stack].y);
    return true;
}

static void loadStartDecks(void)
{
    static DeckMissing missing;
    s.setupCount = 0;
    for (int i = 0; i < g_play.game->startDeckCount; i++) {
        deckReadBuiltIn(&s.deck, g_play.game, g_play.game->startDecks[i], &missing);
        addDeck(&missing);
    }
    afterLoading();
}

static void openDecks(void)
{
    deckLoadOpen(g_play.game, s.search.reprint, s.deckFolder);
    s.dialog = LOADING;
}

static void applySettings(void)
{
    static const float steps[] = {1.04f, 0.5f, 0.2f}; // as in CGS
    table->layout.keepSingle = !g_settings.autoStack;
    table->layout.rowStep = steps[g_settings.overlap];
    tableArrange(table);
    inputEnableShaking(g_settings.shakeDice);
}

// All that is not on the table
static void resetPlayer(void)
{
    s.touch = NO_TOUCH;
    s.waiting = false;
    g_play.dragging = g_play.holding = false;
    table->points = g_play.game->startPoints;
    g_play.selected = (Selection){NOTHING, 0};
    g_play.viewing = 0;
    g_play.rollFrames = 0;
    playResetView();
    table->layout.facing = -g_play.angle;
    applySettings();
}

static void clearTable(void)
{
#ifdef SELFTEST
    u64 seed = 1;
#else
    u64 seed = svcGetSystemTick() ^ osGetTime() << 32;
#endif
    TableLayout layout = setupLayout(g_play.game);
    tableClear(table, &layout, seed);
    table->layout.ownDeck = g_play.client != NULL;
    resetPlayer();
}

static void askForDecks(void)
{
    const Game *game = g_play.game;
    if (game->startDeckCount == 0) {
        openDecks();
    } else if (settingsAlwaysLoads(game->id)) {
        loadStartDecks();
    } else {
        char text[LIST_TEXT * 2] = "Load ";
        for (int i = 0; i < game->startDeckCount; i++) {
            size_t length = strlen(text);
            snprintf(text + length, sizeof text - length, "%s'%s'", i ? " and " : "",
                     packDeckName(&game->pack, game->startDecks[i]));
        }
        textCopy(text + strlen(text), sizeof text - strlen(text), "?", 1);
        openList(FOR_START, text, 1);
        listAdd(&s.list, 0, "Yes");
        listAdd(&s.list, 1, "No, another deck...");
        listAdd(&s.list, 2, "Always");
    }
}

static void startAgain(void)
{
    clearTable();
    askForDecks();
}

// Once the player has joined, or after a restart
static void startOnline(void)
{
    s.dialog = NO_DIALOG;
    resetPlayer();
    if (onlineHosting() || g_play.game->sharing == DECK_INDIVIDUAL)
        askForDecks();
    else if (g_play.game->sharing == DECK_ASKED)
        ask(ASK_SHARE, "Would you like to share the host's deck?");
    else
        s.waiting = true;
    if (s.waiting)
        NOTICE("Waiting for the host's deck. You can also load your own.");
}

// Uses the deck of the host as soon as there is one.
static void shareDeck(void)
{
    const CtpPlayer *host = clientPlayer(g_play.client, 1);
    int stack = host && host->deck ? tableFind(table, host->deck) : -1;
    if (stack < 0)
        return;
    s.waiting = false;
    g_play.notice[0] = '\0'; // that it waits
    table->deck = host->deck;
    s.setupCount = 1;
    setupShared(&s.setups[0], table, g_play.game, &s.search, stack, g_play.seat);
    playShow(table->stacks[stack].x, table->stacks[stack].y);
    afterLoading();
}

// --- Starting and saving ---

const char *playStart(Game *game, const char *savePath, const char *deckFolder)
{
    memset(&s, 0, sizeof s);
    memset(&g_play, 0, sizeof g_play);
    g_play.game = game;
    s.deckFolder = deckFolder;
    s.sinceTap = DOUBLE_TAP_FRAMES;
    playOnlineStart();
    snprintf(s.savePath, sizeof s.savePath, "%s", savePath);
    if (!searchOpen(&s.search, game))
        return "Not enough memory";
    float handScale = fminf(54 / game->cardWidth, 52 / game->cardHeight);
    g_play.handW = roundf(game->cardWidth * handScale);
    g_play.handH = roundf(game->cardHeight * handScale);

    SaveView view;
    clearTable();
    if (g_play.client) {
        clientJoin(g_play.client, game, table, g_settings.playerName);
        return NULL;
    }
    if (saveRead(savePath, table, &view, &game->pack, s.saving)) {
        applySettings();
        playSetZoom(view.zoom > 0 ? view.zoom : 1, view.angle);
        playMoveView(view.viewX, view.viewY);
        return NULL;
    }
    startAgain();
    if (saveExists(savePath))
        NOTICE("The saved game does not fit this version of the game pack");
    return NULL;
}

static bool save(void)
{
    SaveView view = {g_play.viewX, g_play.viewY, g_play.zoom, g_play.angle};
    if (g_play.client || (table->cardCount == 0 && table->itemCount == 0))
        return true; // it is not only this player's, or nothing has begun
    size_t length = saveEncode(table, &view, &g_play.game->pack, s.saving);
    if (length == s.savedLength && memcmp(s.saving, s.saved, length) == 0)
        return true;
    if (!saveWrite(s.savePath, s.saving, length)) {
        NOTICE("The game could not be saved to the SD card");
        return false;
    }
    memcpy(s.saved, s.saving, length);
    s.savedLength = length;
    return true;
}

void playClose(void)
{
    save(); // does nothing if it was saved already
    settingsSave();
    inputEnableShaking(false);
    if (s.dialog == SEARCHING)
        explorerClose();
    searchClose(&s.search);
    if (g_play.client)
        g_play.client->onChange = NULL;
}

// --- Cards ---

static void findSpace(float *x, float *y)
{
    SetupArea area = playVisible();
    if (tableFindSpace(table, area.left, area.top, area.right, area.bottom, x, y))
        return;
    *x = g_play.viewX;
    *y = g_play.viewY;
}

// How a card lies when it is put on the table, upright for this player
static float cardRotation(u32 card)
{
    return fmodf(setupRotation(g_play.game, card) + table->layout.facing, 360);
}

// Moves a card, to free space if it goes to the table. Selects it, or the next one in the hand so that
// several can be played in a row.
static void moveCard(TablePlace from, TablePlace to)
{
    Selection before = g_play.selected;
    bool lone = from.kind == ON_STACK && table->stacks[from.index].count == 1;
    if (to.kind == ON_TABLE) {
        findSpace(&to.x, &to.y);
        to.rotation = cardRotation(table->cards[tableCardAt(table, from)].card);
    }
    int card = tableCardAt(table, from);
    TablePlace now = tableMove(table, from, to);
    if (to.kind == ON_TABLE) {
        if (before.place == VIEWED)
            table->cards[card].faceUp = true; // as it was shown
        now.index = tableDrop(table, now.index);
    }
    if (before.place == HAND)
        playSelectHand(before.index);
    else if (before.place == VIEWED && playViewed() >= 0) {
        int last = table->stacks[playViewed()].count - 1;
        g_play.selected.index = (int)before.index < last ? (int)before.index : last;
    } else if (now.kind == ON_STACK)
        playSelectStack(now.index);
    else if (now.index == table->currentHand && (lone || before.place == VIEWED) && !g_play.handHidden)
        playSelectHand(now.position);
}

static TablePlace currentHand(void)
{
    return (TablePlace){.kind = IN_HAND, .index = table->currentHand, .position = -1};
}

static void flipCard(TablePlace place)
{
    TableCard *card = &table->cards[tableCardAt(table, place)];
    card->faceUp = !card->faceUp;
}

static void openMove(bool all)
{
    TablePlace from;
    if (!playSelectedCard(&from))
        return;
    bool alone = from.kind == ON_STACK && table->stacks[from.index].count == 1;
    int count = 0;
    char title[LIST_TEXT * 2];
    s.movingAll = all;
    snprintf(title, sizeof title, "Move %s to", all ? stackTitle(from.index) : cardName(from));
    openList(FOR_MOVE, title, 1);
#define TARGET(...) if (count < LIST_MAX) listAdd(&s.list, count, __VA_ARGS__), s.targets[count++]
    if (!alone && !all)
        TARGET("The table") = (TablePlace){.kind = ON_TABLE};
    for (int i = 0; i < table->handCount; i++)
        if (from.kind != IN_HAND || from.index != i)
            TARGET(i == table->currentHand && table->handCount == 1 ? "Hand" : "Hand %d", i + 1) =
                (TablePlace){.kind = IN_HAND, .index = i, .position = -1};
    for (int i = 0; i < table->layout.zoneCount && !all; i++) {
        const GameZone *zone = &g_play.game->zones[i];
        if (zone->kind != ZONE_DICE && !(alone && table->stacks[from.index].zone == i))
            TARGET("%s", zone->title[0] ? zone->title : zone->kind == ZONE_ROW ? "Row of cards" : "Column of cards") =
                (TablePlace){.kind = IN_ZONE, .index = i, .position = -1};
    }
    for (int i = table->stackCount - 1; i >= 0; i--)
        if (table->stacks[i].count > 1 && !(from.kind == ON_STACK && from.index == i))
            TARGET("%s", stackTitle(i)) = (TablePlace){.kind = ON_STACK, .index = table->stacks[i].id};
    if (from.kind == ON_STACK && !alone && !all)
        TARGET("The bottom of the stack") = (TablePlace){.kind = ON_STACK, .index = table->stacks[from.index].id, .position = -1};
#undef TARGET
}

static void moveTo(TablePlace to)
{
    TablePlace from;
    if (!playSelectedCard(&from))
        return;
    if (to.kind == ON_STACK && (to.index = tableFind(table, to.index)) < 0) {
        NOTICE("This stack is gone");
        return;
    }
    if (!s.movingAll) {
        moveCard(from, to);
    } else if (to.kind == IN_HAND) {
        tableMoveAll(table, from.index, to.index, -1);
        g_play.selected = (Selection){NOTHING, 0};
    } else {
        playSelectStack(tableStackOn(table, from.index, to.index));
    }
}

static void saveStack(void)
{
    int stack = playSelectedStack();
    if (stack < 0)
        return;
    char date[16] = "2027-01-01";
#ifndef SELFTEST
    time_t now = time(NULL);
    strftime(date, sizeof date, "%Y-%m-%d", localtime(&now));
#endif
    const char *name = tableName(table, stack);
    snprintf(s.deck.name, sizeof s.deck.name, "%.60s %s", *name ? name : g_play.game->originalName, date);
    s.deck.count = 0;
    for (int card = table->stacks[stack].top; card >= 0; card = table->cards[card].below)
        deckInsert(&s.deck, s.deck.count, table->cards[card].card);
    deckTextSave(g_play.game, s.search.reprint, s.deckFolder, &s.deck, "");
    s.dialog = SAVING;
}

static void viewStack(int stack)
{
    g_play.viewing = playViewed() == stack ? 0 : table->stacks[stack].id;
    g_play.viewerScroll = 0;
}

static void askToDelete(void)
{
    TablePlace place;
    char text[sizeof s.question];
    if (!playSelectedCard(&place))
        return;
    int stack = playSelectedStack();
    if (stack >= 0 && table->stacks[stack].count > 1)
        snprintf(text, sizeof text, "Delete %s?", stackTitle(stack));
    else
        snprintf(text, sizeof text, "Delete %s?", cardName(place));
    ask(ASK_DELETE, text);
}

static void deleteSelected(void)
{
    TablePlace place;
    if (!playSelectedCard(&place))
        return;
    if (g_play.selected.place == STACK)
        tableDeleteStack(table, place.index);
    else
        tableDelete(table, place);
    if (g_play.selected.place == HAND)
        playSelectHand(place.position);
    else
        g_play.selected = (Selection){NOTHING, 0};
}

static void takeResults(void)
{
    const u32 *cards;
    const char *query;
    int count = explorerPicked(&cards, &query);
    float x, y;
    findSpace(&x, &y);
    int stack = tableAddCards(table, cards, count, count == 1, x, y);
    if (stack < 0) {
        NOTICE("The table has no room for so many cards");
        return;
    }
    if (count > 1)
        tableSetName(table, stack, *query ? query : "All cards");
    else
        table->stacks[stack].rotation = cardRotation(cards[0]);
    playSelectStack(tableDrop(table, stack));
}

// --- Dice and counters ---

// Finds a place for a die or counter that covers no other, starting in the middle of the view.
static void addItem(int sides, int value)
{
    const float step = playItemSize() + 6;
    const int columns = fmaxf(1, (BOTTOM_W - step) / step);
    float x = 0, y = 0;
    for (int i = 0; i < TABLE_MAX_ITEMS; i++) {
        int column = i % columns, row = i / columns; // 0, 1, -1, 2, -2, ...
        x = BOTTOM_W / 2 + (column + 1) / 2 * (column % 2 ? step : -step);
        y = (BAR_H + playTableBottom()) / 2 + (row + 1) / 2 * (row % 2 ? -step : step);
        if (playItemAt(x, y) < 0)
            break;
    }
    float tableX, tableY;
    playToTable(x, y, &tableX, &tableY);
    int item = tableAddItem(table, sides, value, TABLE_WHITE, tableX, tableY);
    if (item >= 0)
        g_play.selected = (Selection){ITEM, table->items[item].id};
    else
        NOTICE("There is no room for more dice and counters");
}

static void roll(int item)
{
    tableRoll(table, item);
    playRoll(table->items[item].id);
}

// Those in a zone, or all if it is negative.
static int rollAll(int zone)
{
    int count = 0;
    for (int i = 0; i < table->itemCount; i++) {
        const TableItem *item = &table->items[i];
        if (item->sides == 0 || (zone >= 0 && tableZoneAt(table, item->x, item->y, 1 << ZONE_DICE) != zone))
            continue;
        roll(i);
        count++;
    }
    return count;
}

static bool typeNumber(const char *hint, int *value)
{
    char text[8];
    int32_t number;
    snprintf(text, sizeof text, "%d", *value);
    if (!inputText(hint, text, sizeof text, true) || !textInteger(text, strlen(text), &number))
        return false;
    *value = number;
    return true;
}

static void openColors(void)
{
    static const char *const names[TABLE_COLORS] = {"White", "Red", "Green", "Blue", "Gray"};
    openList(FOR_COLOR, "Color", 1);
    for (int i = 0; i < TABLE_COLORS; i++)
        listAdd(&s.list, i, "%s", names[i]);
    s.list.focus = table->items[playSelectedItem()].color;
}

static void actOnItem(int action)
{
    int index = playSelectedItem();
    TableItem *item = &table->items[index];
    int number = action == SIDES ? item->sides : item->value;
    switch (action) {
    case ROLL: roll(index); break;
    case PLUS: tableSetValue(table, index, item->sides && item->value == item->sides ? 1 : item->value + 1); break;
    case MINUS: tableSetValue(table, index, item->sides && item->value == 1 ? item->sides : item->value - 1); break;
    case VALUE:
        if (typeNumber("Value", &number))
            tableSetValue(table, index, number);
        break;
    case SIDES:
        if (typeNumber("Number of sides", &number))
            tableSetSides(table, index, number);
        break;
    case COLOR: openColors(); break;
    case DELETE:
        tableRemoveItem(table, index);
        g_play.selected = (Selection){NOTHING, 0};
        break;
    }
}

// --- Settings ---

static const char *onOff(bool on)
{
    return on ? "on" : "off";
}

static void listSettings(void)
{
    static const char *const overlaps[] = {"none", "some", "much"}, *const sizes[] = {"standard", "large", "extra large"};
    int focus = s.list.focus;
    Scroll scroll = s.list.scroll;
    bool again = s.dialog == LIST && s.purpose == FOR_SETTINGS;
    openList(FOR_SETTINGS, "Play Settings", 1);
    List *list = &s.list;
    listAdd(list, SET_START, "Always load the start decks: %s", onOff(settingsAlwaysLoads(g_play.game->id)));
    listAdd(list, SET_STACK, "Stack cards put on each other: %s", onOff(g_settings.autoStack));
    listAdd(list, SET_VIEW, "Double tap shows a stack's cards: %s", onOff(g_settings.viewStacks));
    listAdd(list, SET_OVERLAP, "Overlap of cards in rows: %s", overlaps[g_settings.overlap]);
    listAdd(list, SET_SIZE, "Dice and counters: %s", sizes[g_settings.pieceSize]);
    listAdd(list, SET_ROLL, "Double tap rolls a die: %s", onOff(g_settings.rollDice));
    listAdd(list, SET_SHAKE, "Shake to roll all dice: %s", onOff(g_settings.shakeDice));
    listAdd(list, SET_SIDES, "Sides of new dice: %d", g_settings.dieSides);
    listAdd(list, SET_ACTIONS, "Buttons for the selected card: %s", onOff(g_settings.showActions));
    listAdd(list, SET_NAME, "Player name: %s", g_settings.playerName);
    listAdd(list, SET_RULES, "Rules of the game");
    if (again) {
        list->focus = focus;
        list->scroll = scroll;
    }
}

static void changeSetting(int setting)
{
    char name[sizeof g_settings.playerName];
    switch (setting) {
    case SET_START: settingsSetAlwaysLoad(g_play.game->id, !settingsAlwaysLoads(g_play.game->id)); break;
    case SET_STACK: g_settings.autoStack = !g_settings.autoStack; break;
    case SET_VIEW: g_settings.viewStacks = !g_settings.viewStacks; break;
    case SET_OVERLAP: g_settings.overlap = (g_settings.overlap + 1) % 3; break;
    case SET_SIZE: g_settings.pieceSize = (g_settings.pieceSize + 1) % 3; break;
    case SET_ROLL: g_settings.rollDice = !g_settings.rollDice; break;
    case SET_SHAKE: g_settings.shakeDice = !g_settings.shakeDice; break;
    case SET_SIDES: {
        int sides = g_settings.dieSides;
        if (typeNumber("Number of sides", &sides))
            g_settings.dieSides = sides < 1 ? 1 : sides > TABLE_MAX_SIDES ? TABLE_MAX_SIDES : sides;
        break;
    }
    case SET_ACTIONS: g_settings.showActions = !g_settings.showActions; break;
    case SET_NAME:
        strcpy(name, g_settings.playerName);
        if (inputText("Player name", name, sizeof name, false) && *name)
            strcpy(g_settings.playerName, name);
        break;
    case SET_RULES:
        if (g_play.game->rulesUrl[0])
            NOTICE("Rules: %.140s", g_play.game->rulesUrl);
        else
            NOTICE("This game does not say where its rules are");
        return;
    }
    applySettings();
    listSettings();
}

// --- Actions ---

int playActions(int ids[ACTIONS], const char *texts[ACTIONS])
{
    int count = 0;
#define ADD(id, text) (ids[count] = (id), texts[count++] = (text))
    TablePlace place;
    if (g_settings.showActions && playSelectedItem() >= 0) {
        bool die = table->items[playSelectedItem()].sides > 0;
        if (die)
            ADD(ROLL, "Roll"), ADD(SIDES, "Sides");
        ADD(MINUS, "-");
        ADD(VALUE, "");
        ADD(PLUS, "+");
        ADD(COLOR, "Color");
        ADD(DELETE, "Delete");
    } else if (g_settings.showActions && playSelectedCard(&place)) {
        if (g_play.selected.place == HAND) {
            ADD(PLAY, "Play");
            ADD(PLAY_DOWN, "Face down");
        } else if (g_play.selected.place == VIEWED) {
            ADD(DRAW, "Take");
            ADD(PLAY, "Play");
        } else if (table->stacks[place.index].count > 1) {
            ADD(DRAW, "Draw");
            ADD(VIEW, "View");
            ADD(FLIP, "Flip");
            ADD(SHUFFLE, "Shuffle");
        } else {
            ADD(FLIP, "Flip");
            ADD(ROTATE, "Rotate");
            ADD(TAP, "Tap");
        }
        ADD(MOVE, "Move");
        if (count < 5) // more would be too narrow for these
            ADD(DELETE, "Delete");
    } else {
        ADD(POINTS_DOWN, "-");
        ADD(POINTS, "");
        ADD(POINTS_UP, "+");
        ADD(SEARCH, "Cards");
        ADD(DECKS, "Decks");
    }
#undef ADD
    return count;
}

// Everything that can be done with the selected card or stack
static void openActions(void)
{
    TablePlace place;
    List *list = &s.list;
    if (!playSelectedCard(&place)) {
        NOTICE("Select a card first");
        return;
    }
    int stack = playSelectedStack();
    bool many = stack >= 0 && table->stacks[stack].count > 1;
    openList(FOR_ACTION, many ? stackTitle(stack) : cardName(place), many ? 2 : 1);
    if (g_play.selected.place == HAND) {
        listAdd(list, PLAY, "Play");
        listAdd(list, PLAY_DOWN, "Play face down");
    } else {
        listAdd(list, DRAW, many ? "Draw a card" : "Take into the hand");
        if (many) {
            listAdd(list, DEAL, "Draw X...");
            listAdd(list, VIEW, playViewed() == stack ? "Close the cards" : "View the cards");
            listAdd(list, SHUFFLE, "Shuffle...");
        }
        listAdd(list, FLIP, many ? "Flip the top card" : "Flip");
        if (many)
            listAdd(list, FLIP_ALL, "Flip all");
        if (stack >= 0) {
            listAdd(list, ROTATE, "Rotate");
            listAdd(list, TAP, "Tap");
        }
    }
    listAdd(list, MOVE, many ? "Move a card to..." : "Move to...");
    if (many) {
        listAdd(list, MOVE_ALL, "Move all to...");
        listAdd(list, SAVE_DECK, "Save as a deck...");
    }
    listAdd(list, DELETE, "Delete...");
}

// The stacks that cards can be dealt from, by their ids
static void openDeckList(void)
{
    int deck = tableDeck(table);
    openList(FOR_DECK, "Draw from", 1);
    for (int i = 0; i < table->stackCount && s.list.count < LIST_MAX - 1; i++) {
        if (i == deck)
            s.list.focus = s.list.count;
        if (i == deck || table->stacks[i].count > 1)
            listAdd(&s.list, table->stacks[i].id, "%s", stackTitle(i));
    }
    if (s.list.count == 0)
        openDecks();
    else
        listAdd(&s.list, 0, deck < 0 ? "Load a deck..." : "Load another deck...");
}

static void chooseDeck(int id)
{
    if (id == 0) {
        openDecks();
        return;
    }
    int stack = tableFind(table, id);
    if (stack < 0) {
        NOTICE("This stack is gone");
        return;
    }
    table->deck = id;
    s.waiting = false;
    // Show which one it is.
    playSelectStack(stack);
    playShow(table->stacks[stack].x, table->stacks[stack].y);
}

static void openMenu(void)
{
    static const char *const names[] = {[KEEP_PLAYING] = "Keep playing", [DEAL] = "Draw X...",
        [SEARCH] = "Cards...", [DECKS] = "Load a deck...", [ADD_DIE] = "Add a die", [ADD_COUNTER] = "Add a counter",
        [ADD_HAND] = "Add a hand", [REMOVE_HAND] = "Remove this hand", [ROLL_ALL] = "Roll all dice",
        [CHOOSE_DECK] = "Active deck...", [RESET_VIEW] = "Reset the view", [SETTINGS] = "Settings...", [HELP] = "Help", [RESTART] = "Restart...",
        [LEAVE] = "Save and leave"};
    static const int rows[] = {KEEP_PLAYING, LEAVE, DEAL, DECKS, SEARCH, CHOOSE_DECK, ADD_DIE, ADD_COUNTER, ROLL_ALL,
                               ADD_HAND, RESET_VIEW, SETTINGS, HELP, RESTART};
    openList(FOR_ACTION, g_play.game->name, 2);
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        int action = rows[i] == ADD_HAND && table->handCount == TABLE_MAX_HANDS ? REMOVE_HAND : rows[i];
        listAdd(&s.list, action, "%s", action == LEAVE && g_play.client ? "Leave the game..." : names[action]);
    }
}

static void removeHand(void)
{
    if (table->handCount == 1)
        NOTICE("There is always one hand");
    else if (table->hands[table->currentHand].count > 0)
        ask(ASK_REMOVE_HAND, "Remove this hand with its cards?");
    else
        tableRemoveHand(table, table->currentHand);
}

static void addHand(void)
{
    if (tableAddHand(table)) {
        table->currentHand = table->handCount - 1;
        g_play.handHidden = false;
    } else {
        NOTICE("There can only be %d hands", TABLE_MAX_HANDS);
    }
    if (g_play.selected.place == HAND)
        g_play.selected = (Selection){NOTHING, 0};
}

static void addPoints(int change)
{
    int points = table->points + change;
    table->points = points < -TABLE_MAX_POINTS ? -TABLE_MAX_POINTS : points > TABLE_MAX_POINTS ? TABLE_MAX_POINTS : points;
}

static void perform(int action)
{
    TablePlace place;
    int number = table->points, stack;
    if (playSelectedItem() >= 0 && ((action >= ROLL && action <= MINUS) || action == DELETE)) {
        actOnItem(action);
        return;
    }
    switch (action) {
    case POINTS_DOWN: addPoints(-1); return;
    case POINTS_UP: addPoints(1); return;
    case POINTS:
        if (typeNumber("Points", &number))
            addPoints(number - table->points);
        return;
    case SEARCH: {
        const char *error = explorerOpenToPick(g_play.game);
        if (error)
            NOTICE("%s", error);
        else
            s.dialog = SEARCHING;
        return;
    }
    case DECKS: openDecks(); return;
    case DEAL:
        stack = playSelectedStack();
        if (stack >= 0 && table->stacks[stack].count > 1)
            table->deck = table->stacks[stack].id;
        openDeal(g_play.game->startHand > 0 ? g_play.game->startHand : 1);
        return;
    case CHOOSE_DECK: openDeckList(); return;
    case ADD_DIE: addItem(g_settings.dieSides, 1); if (playSelectedItem() >= 0) roll(playSelectedItem()); return;
    case ADD_COUNTER: addItem(0, 1); return;
    case ADD_HAND: addHand(); return;
    case REMOVE_HAND: removeHand(); return;
    case ROLL_ALL:
        if (rollAll(-1) == 0)
            NOTICE("There are no dice to roll");
        return;
    case RESET_VIEW: playResetView(); return;
    case SETTINGS: listSettings(); return;
    case HELP: s.dialog = HELPING; return;
    case RESTART:
        ask(ASK_RESTART, g_play.client ? "Clear the table for all players, and start again?" : "Clear the table and start again?");
        return;
    case LEAVE:
        if (g_play.client) {
            ask(ASK_LEAVE, onlineHosting() ? "End the game for all players?" : "Leave the game, without the cards in your hand?");
            return;
        }
        // If saving fails, say so once before leaving anyway.
        s.leaving = save() || s.saveFailed;
        s.saveFailed = !s.leaving;
        return;
    }
    if (!playSelectedCard(&place))
        return;
    switch (action) {
    case DRAW: moveCard(place, currentHand()); break;
    case PLAY: moveCard(place, (TablePlace){.kind = ON_TABLE}); break;
    case PLAY_DOWN: {
        // Where it goes is only known afterwards, but it is the card itself that is turned over.
        int card = tableCardAt(table, place);
        moveCard(place, (TablePlace){.kind = ON_TABLE});
        table->cards[card].faceUp = false;
        break;
    }
    case VIEW: viewStack(place.index); break;
    case FLIP: flipCard(place); break;
    case FLIP_ALL: tableFlipAll(table, place.index); break;
    case SHUFFLE:
        if (table->stacks[place.index].count > 1)
            ask(ASK_SHUFFLE, "Shuffle this stack?");
        break;
    case ROTATE: tableRotate(table, place.index, g_play.game->rotation); break;
    case TAP: tableTap(table, place.index, g_play.game->rotation); break;
    case MOVE: openMove(false); break;
    case MOVE_ALL: openMove(true); break;
    case SAVE_DECK: saveStack(); break;
    case DELETE: askToDelete(); break;
    }
}

// What a double tap does to a card on the table
static void defaultAction(int stack)
{
    static const int actions[] = {[ACTION_FLIP] = FLIP, [ACTION_MOVE] = MOVE, [ACTION_ROTATE] = ROTATE,
                                  [ACTION_TAP] = TAP, [ACTION_DISCARD] = DELETE};
    int zone = table->stacks[stack].zone;
    perform(actions[zone >= 0 ? g_play.game->zones[zone].action : g_play.game->action]);
}

// --- Touch ---

// What the player is dragging, for others to see
static void setHolder(int seat)
{
    int stack = playSelectedStack(), item = playSelectedItem();
    if (stack >= 0)
        table->stacks[stack].holder = seat;
    else if (item >= 0)
        table->items[item].holder = seat;
}

// Whether what was touched is still there, and nobody else is moving it.
static bool canDrag(void)
{
    if (!playIsThere(s.touched))
        return false;
    int stack = s.touched.place == STACK    ? tableFind(table, s.touched.index)
                : s.touched.place == VIEWED ? playViewed()
                                            : -1;
    const char *holder = playHolder(stack >= 0                ? table->stacks[stack].holder
                                    : s.touched.place == ITEM ? table->items[tableFindItem(table, s.touched.index)].holder
                                                              : 0);
    if (holder)
        NOTICE("%s is moving this", holder);
    return !holder;
}

static void startDrag(void)
{
    if (!canDrag()) {
        s.touch = NO_TOUCH;
        g_play.holding = false;
        return;
    }
    int index = s.touched.index;
    float x, y;
    s.secret = s.touched.place == HAND || s.touched.place == VIEWED;
    playToTable(g_play.touchX, g_play.touchY, &x, &y);
    s.grabX = s.grabY = 0; // cards in the hand are larger, so just center them on the stylus
    s.touch = DRAGGING;
    g_play.dragging = true;
    if (s.touched.place == ITEM) {
        const TableItem *item = &table->items[tableFindItem(table, index)];
        playToScreen(item->x, item->y, &s.grabX, &s.grabY);
        g_play.selected = s.touched;
    } else if (s.touched.place == STACK) {
        int stack = tableFind(table, s.touched.index);
        bool one = table->stacks[stack].count == 1;
        playToScreen(table->stacks[stack].x, table->stacks[stack].y, &s.grabX, &s.grabY);
        stack = g_play.holding ? tableRaise(table, stack) : tableSplitTop(table, stack);
        u32 card = table->cards[table->stacks[stack].top].card;
        if (!one && !g_play.holding && (g_play.client || setupRotation(g_play.game, card) != 0))
            table->stacks[stack].rotation = cardRotation(card);
        playSelectStack(stack);
    } else {
        TablePlace from = {.kind = IN_HAND, .index = table->currentHand, .position = index};
        if (s.touched.place == VIEWED)
            from = (TablePlace){.kind = ON_STACK, .index = playViewed(), .position = index};
        float rotation = cardRotation(table->cards[tableCardAt(table, from)].card);
        TablePlace to = {.kind = ON_TABLE, .x = x, .y = y, .rotation = rotation};
        int card = tableCardAt(table, from);
        playSelectStack(tableMove(table, from, to).index);
        table->cards[card].faceUp = true; // as it was shown
    }
    if (s.touched.place == ITEM || s.touched.place == STACK) {
        s.grabX -= s.startX;
        s.grabY -= s.startY;
    }
    setHolder(g_play.seat);
}

static void endDrag(void)
{
    int stack = table->stackCount - 1, viewed = playViewed();
    Area area = playAreaAt(g_play.touchX, g_play.touchY);
    int tab = area == AREA_TABS ? playTabAt(g_play.touchX) : TAB_NONE, deck = tableDeck(table);
    g_play.dragging = false;
    setHolder(0);
    if (g_play.selected.place == ITEM) {
        g_play.selected.index = table->items[tableMergeCounter(table, playSelectedItem())].id;
        return;
    }
    if (area == AREA_VIEWER && viewed != stack) {
        TablePlace to = {.kind = ON_STACK, .index = viewed, .position = playViewerGap(g_play.touchX)};
        if (table->stacks[stack].count == 1)
            g_play.selected = (Selection){VIEWED, tableMove(table, (TablePlace){.index = stack}, to).position};
        else
            playSelectStack(tableStackOn(table, stack, viewed));
    } else if (tab == TAB_DECK && deck >= 0 && deck != stack) {
        playSelectStack(tableStackOn(table, stack, deck));
    } else if (area == AREA_HAND || area == AREA_TABS) {
        int hand = table->currentHand;
        if (tab == TAB_ADD && tableAddHand(table))
            tab = table->handCount - 1;
        if (tab < table->handCount)
            hand = tab;
        int index = area == AREA_HAND ? playHandGap(g_play.touchX) : table->hands[hand].count;
        tableMoveAll(table, stack, hand, index);
        g_play.selected = (Selection){NOTHING, 0};
        if (hand == table->currentHand && !g_play.handHidden)
            playSelectHand(index);
    } else {
        playSelectStack(tableDrop(table, stack));
    }
}

static void tapTab(int tab)
{
    if (tab == TAB_ADD) {
        addHand();
    } else if (tab == TAB_DECK) {
        openDeckList();
    } else if (tab == TAB_DEAL) {
        g_play.selected = (Selection){NOTHING, 0};
        perform(DEAL);
    } else if (tab == TAB_DRAW) {
        int deck = tableDeck(table);
        if (deck >= 0)
            tableDeal(table, deck, table->currentHand, 1);
        else
            NOTICE("There are no cards to draw");
    } else if (tab < table->handCount) {
        g_play.handHidden = tab == table->currentHand && !g_play.handHidden;
        table->currentHand = tab;
        if (g_play.selected.place == HAND)
            g_play.selected = (Selection){NOTHING, 0};
        playMoveView(g_play.viewX, g_play.viewY);
    }
}

static void tapBar(float x)
{
    int ids[ACTIONS];
    const char *texts[ACTIONS];
    float width, left = playActionX(0, playActions(ids, texts), &width);
    if (x < left)
        openMenu();
    else
        perform(ids[(int)((x - left) / width)]);
}

static void tap(void)
{
    if (s.area == AREA_BAR) {
        tapBar(s.startX);
        return;
    }
    if (s.area == AREA_TABS) {
        tapTab(playTabAt(s.startX));
        return;
    }
    if (!playIsThere(s.touched))
        return;
    bool again = s.sinceTap < DOUBLE_TAP_FRAMES && s.touched.place != NOTHING &&
                 s.touched.place == g_play.selected.place && s.touched.index == g_play.selected.index;
    g_play.selected = s.touched;
    s.sinceTap = again ? DOUBLE_TAP_FRAMES : 0;
    if (s.touched.place == NOTHING && s.area == AREA_TABLE) {
        float x, y;
        int count = 0;
        playToTable(s.startX, s.startY, &x, &y);
        s.zone = tableZoneAt(table, x, y, 1 << ZONE_DICE);
        if (s.zone >= 0)
            tableSum(table, s.zone, &count);
        if (count > 0) {
            char text[32];
            snprintf(text, sizeof text, "Roll %d dice?", count);
            ask(ASK_ROLL, count == 1 ? "Roll the die?" : text);
        }
        return;
    }
    if (!again)
        return;
    if (s.touched.place == ITEM) {
        if (table->items[playSelectedItem()].sides > 0 && g_settings.rollDice)
            roll(playSelectedItem());
    } else if (s.touched.place == STACK) {
        int stack = playSelectedStack();
        if (table->stacks[stack].count > 1 && g_settings.viewStacks)
            viewStack(stack);
        else
            defaultAction(stack);
    } else {
        perform(MOVE);
    }
}

static Selection selectionAt(Area area, int x, int y)
{
    int index = -1;
    if (area == AREA_HAND && (index = playHandAt(x)) >= 0)
        return (Selection){HAND, index};
    if (area == AREA_VIEWER && (index = playViewerAt(x)) >= 0)
        return (Selection){VIEWED, index};
    if (area == AREA_TABLE) {
        float tableX, tableY;
        playToTable(x, y, &tableX, &tableY);
        if ((index = playItemAt(x, y)) >= 0)
            return (Selection){ITEM, table->items[index].id};
        if ((index = tableStackAt(table, tableX, tableY)) >= 0)
            return (Selection){STACK, table->stacks[index].id};
    }
    return (Selection){NOTHING, 0};
}

static void moveTouch(const Input *input)
{
    int dx = input->touch.px - g_play.touchX, dy = input->touch.py - g_play.touchY;
    g_play.touchX += dx;
    g_play.touchY += dy;
    bool moved = abs(g_play.touchX - s.startX) > DRAG_DISTANCE || abs(g_play.touchY - s.startY) > DRAG_DISTANCE;
    if (s.touch == TOUCHING && !moved && s.touched.place == STACK && ++s.heldFrames == HOLD_FRAMES) {
        g_play.holding = playIsThere(s.touched);
        g_play.selected = g_play.holding ? s.touched : (Selection){NOTHING, 0};
    }
    if (s.touch == TOUCHING && moved && s.area != AREA_BAR && s.area != AREA_TABS) {
        bool sideways = abs(g_play.touchX - s.startX) > abs(g_play.touchY - s.startY);
        g_play.holding |= (input->held & KEY_L) != 0;
        if (s.area == AREA_VIEWER && (sideways || s.touched.place == NOTHING))
            s.touch = SCROLLING;
        else if (s.touched.place != NOTHING)
            startDrag();
        else if (s.area == AREA_TABLE)
            s.touch = PANNING;
    }
    if (s.touch == SCROLLING) {
        g_play.viewerScroll = fmaxf(0, fminf(playViewerWidth(), g_play.viewerScroll - dx));
    } else if (s.touch == PANNING) {
        float fromX, fromY, toX, toY;
        playToTable(g_play.touchX - dx, g_play.touchY - dy, &fromX, &fromY);
        playToTable(g_play.touchX, g_play.touchY, &toX, &toY);
        playMoveView(g_play.viewX + fromX - toX, g_play.viewY + fromY - toY);
    }
}

static void updateTouch(const Input *input)
{
    if (s.sinceTap < DOUBLE_TAP_FRAMES)
        s.sinceTap++;
    if (input->down & KEY_TOUCH) {
        s.touch = TOUCHING;
        s.heldFrames = 0;
        g_play.holding = false;
        s.startX = g_play.touchX = input->touch.px;
        s.startY = g_play.touchY = input->touch.py;
        s.area = playAreaAt(s.startX, s.startY);
        s.touched = selectionAt(s.area, s.startX, s.startY);
    } else if (s.touch != NO_TOUCH && (input->held & KEY_TOUCH)) {
        moveTouch(input);
    } else if (s.touch != NO_TOUCH) {
        bool tapped = s.touch == TOUCHING && !g_play.holding;
        if (s.touch == DRAGGING)
            endDrag();
        s.touch = NO_TOUCH;
        g_play.holding = false;
        if (tapped)
            tap();
    }

    if (s.touch == DRAGGING) {
        // Every frame, as the Circle Pad may move the table underneath.
        float x, y, toX = g_play.touchX + s.grabX, toY = g_play.touchY + s.grabY;
        if (g_play.selected.place == ITEM) {
            float half = playItemSize() / 2;
            playToTable(toX, fmaxf(BAR_H + half, fminf(toY, playTableBottom() - half)), &x, &y);
            tableMoveItem(table, playSelectedItem(), x, y);
        } else {
            playToTable(toX, toY, &x, &y);
            table->stacks[table->stackCount - 1].x = x;
            table->stacks[table->stackCount - 1].y = y;
        }
    }
}

// --- Input ---

// ZL and ZR tap the tabs of the hands, except for a die or counter.
static void pressHands(const Input *input)
{
    if (input->down & KEY_ZL)
        tapTab(0);
    else if (input->down & KEY_ZR)
        tapTab(table->handCount > 1 ? 1 : TAB_ADD);
}

// With nothing selected, the buttons are those of the bar and the tabs.
static void pressUnselected(const Input *input)
{
    if (input->down & KEY_A)
        tapTab(TAB_DRAW);
    else if (input->down & KEY_B)
        tapTab(TAB_DEAL);
    else if (input->down & KEY_X)
        perform(DECKS);
    else if (input->down & KEY_Y)
        perform(SEARCH);
    else
        pressHands(input);
}

static void tapShoulder(bool right)
{
    int stack = playSelectedStack();
    if (playSelectedItem() >= 0)
        perform(right ? PLUS : MINUS);
    else if (g_play.selected.place == NOTHING)
        perform(right ? POINTS_UP : POINTS_DOWN);
    else if (right && stack >= 0)
        perform(table->stacks[stack].count > 1 ? SHUFFLE : g_play.game->action == ACTION_TAP ? TAP : ROTATE);
}

// L and R do what they do when they are let go, as holding them changes what other controls do.
static void updateShoulders(const Input *input)
{
    u32 held = input->held & SHOULDERS;
    bool others = (input->held & ~SHOULDERS) || held == SHOULDERS || abs(input->circle.dx) > 20 ||
                  abs(input->circle.dy) > 20;
    if (s.dialog || others) {
        s.tapping = 0;
    } else if (input->down & SHOULDERS) {
        s.tapping = held;
    } else if (s.tapping && !held) {
        bool right = s.tapping == KEY_R;
        s.tapping = 0;
        tapShoulder(right);
    }
}

static void pressItem(const Input *input)
{
    bool die = table->items[playSelectedItem()].sides > 0;
    if (input->down & KEY_A)
        perform(die ? ROLL : VALUE);
    else if (input->down & KEY_X)
        perform(DELETE);
    else if (input->down & KEY_Y)
        perform(COLOR);
    else if (die && (input->down & KEY_ZL))
        perform(SIDES);
    else if (die && (input->down & KEY_ZR))
        perform(VALUE);
}

static void pressButtons(const Input *input)
{
    if (g_play.selected.place == NOTHING) {
        pressUnselected(input);
        return;
    }
    if (playSelectedItem() >= 0) {
        pressItem(input);
        return;
    }
    int stack = playSelectedStack();
    bool many = stack >= 0 && table->stacks[stack].count > 1;
    if (input->down & KEY_X)
        openActions();
    else if (input->down & KEY_A)
        perform(g_play.selected.place == HAND ? PLAY : DRAW);
    else if (input->down & KEY_Y)
        perform(g_play.selected.place == HAND ? PLAY_DOWN : many && (input->held & KEY_L) ? FLIP_ALL : FLIP);
    else
        pressHands(input);
}

static void answer(bool yes)
{
    s.dialog = NO_DIALOG;
    if (s.asking == ASK_PLAY) {
        for (int i = 0; i < s.setupCount && yes; i++)
            setupPlay(&s.setups[i], table);
        int deck = tableDeck(table);
        if (playSelectedStack() < 0 && deck >= 0)
            playSelectStack(deck);
        offerHand();
        return;
    }
    if (s.asking == ASK_SHARE) {
        s.waiting = yes;
        if (!yes)
            askForDecks();
        return;
    }
    if (!yes)
        return;
    switch (s.asking) {
    case ASK_SHUFFLE:
        if (playSelectedStack() >= 0)
            tableShuffle(table, playSelectedStack());
        NOTICE("Shuffled");
        break;
    case ASK_DELETE: deleteSelected(); break;
    case ASK_REMOVE_HAND:
        tableRemoveHand(table, table->currentHand);
        if (g_play.selected.place == HAND)
            g_play.selected = (Selection){NOTHING, 0};
        break;
    case ASK_ROLL: rollAll(s.zone); break;
    case ASK_RESTART:
        if (g_play.client) {
            clientRestart(g_play.client); // startOnline() follows, as for all players
            break;
        }
        saveDelete(s.savePath);
        s.savedLength = 0;
        startAgain();
        break;
    case ASK_LEAVE: s.leaving = true; break;
    case ASK_PLAY:
    case ASK_SHARE: break;
    }
}

static void choose(int id)
{
    Purpose purpose = s.purpose;
    if (purpose != FOR_SETTINGS)
        s.dialog = NO_DIALOG;
    switch (purpose) {
    case FOR_ACTION: perform(id); break;
    case FOR_START:
        if (id == 1) {
            openDecks();
            break;
        }
        if (id == 2) {
            settingsSetAlwaysLoad(g_play.game->id, true);
            settingsSave();
        }
        loadStartDecks();
        break;
    case FOR_MOVE: moveTo(s.targets[id]); break;
    case FOR_DECK: chooseDeck(id); break;
    case FOR_COLOR:
        if (playSelectedItem() >= 0)
            table->items[playSelectedItem()].color = id;
        break;
    case FOR_SETTINGS: changeSetting(id); break;
    }
}

// The dialog to deal cards. Its buttons are drawn by drawDealing().
static void updateDealing(const Input *input)
{
    static bool touching;
    static int x, y;
    int deck = tableDeck(table), change = 0, count = deck < 0 ? 0 : table->stacks[deck].count;
    bool deal = input->down & KEY_A, close = input->down & (KEY_B | KEY_START);
    if (input->repeat & (KEY_RIGHT | KEY_UP))
        change = 1;
    else if (input->repeat & (KEY_LEFT | KEY_DOWN))
        change = -1;
    if (input->down & KEY_TOUCH) {
        touching = true;
        x = input->touch.px;
        y = input->touch.py;
    } else if (touching && !(input->held & KEY_TOUCH)) {
        touching = false;
        if (y >= 98 && y < 130 && x >= 40 && x < 280)
            change = x < 120 ? -1 : x >= 200 ? 1 : 0;
        else if (y >= 142 && y < 174 && x >= 40 && x < 280)
            *(x < 160 ? &close : &deal) = true;
    }
    s.dealCount += change;
    s.dealCount = s.dealCount < 1 ? 1 : s.dealCount > count ? count : s.dealCount;
    if (deal && count > 0)
        tableDeal(table, deck, table->currentHand, s.dealCount);
    if (deal || close || count == 0) // others may have taken the last cards
        s.dialog = NO_DIALOG;
}

static void updateDialog(const Input *input)
{
    static DeckMissing missing;
    u32 builtIn;
    int chosen;
    switch (s.dialog) {
    case LIST:
        chosen = listUpdate(&s.list, input);
        if (chosen >= 0) {
            choose(chosen);
        } else if (chosen == LIST_CLOSED) {
            s.dialog = NO_DIALOG;
            settingsSave();
        }
        break;
    case QUESTION: {
        Answer given = questionUpdate(input);
        if (given != ANSWER_NONE)
            answer(given == ANSWER_YES);
        break;
    }
    case DEALING: updateDealing(input); break;
    case LOADING: {
        LoadResult result = deckLoadUpdate(input, &s.deck, &missing, &builtIn);
        if (result == LOAD_OPEN)
            break;
        s.dialog = NO_DIALOG;
        s.setupCount = 0;
        if (result == LOAD_DONE && addDeck(&missing))
            afterLoading();
        break;
    }
    case SAVING: {
        TextResult result = deckTextUpdate(input);
        if (result == TEXT_OPEN)
            break;
        s.dialog = NO_DIALOG;
        if (result == TEXT_SAVED)
            NOTICE("Saved as %s", deckTextName());
        break;
    }
    case SEARCHING: {
        ExplorerResult result = explorerUpdate(input);
        if (result == EXPLORER_OPEN)
            break;
        s.dialog = NO_DIALOG;
        if (result == EXPLORER_PICKED)
            takeResults();
        explorerClose();
        break;
    }
    case HELPING:
        if (input->down & (KEY_A | KEY_B | KEY_START | KEY_TOUCH))
            s.dialog = NO_DIALOG;
        break;
    case NO_DIALOG: break;
    }
}

// Whether the Circle Pad is moving what is selected. It counts as dragged then.
static bool isSteering(void)
{
    return g_play.dragging && s.touch != DRAGGING;
}

static void startSteering(void)
{
    s.touched = g_play.selected;
    if (!canDrag())
        return;
    int stack = playSelectedStack(), item = playSelectedItem();
    if (stack >= 0) {
        stack = tableRaise(table, stack); // all of its cards
        playSelectStack(stack);
    }
    s.steerX = stack >= 0 ? table->stacks[stack].x : table->items[item].x;
    s.steerY = stack >= 0 ? table->stacks[stack].y : table->items[item].y;
    s.secret = false;
    g_play.dragging = true;
    setHolder(g_play.seat);
}

static void stopSteering(void)
{
    int stack = playSelectedStack(), item = playSelectedItem();
    g_play.dragging = false;
    setHolder(0);
    if (stack >= 0)
        playSelectStack(tableDrop(table, stack));
    else if (item >= 0)
        g_play.selected.index = table->items[tableMergeCounter(table, item)].id;
    playShowSelected(); // the grid or a zone may have moved it
}

// Moves what is selected by pixels, inside the mat. The view follows when it reaches an edge.
static void steer(float dx, float dy)
{
    float x, y, middleX, middleY, screenX, screenY;
    float limitX = table->layout.matWidth / 2, limitY = table->layout.matHeight / 2;
    int stack = playSelectedStack();
    playToTable(dx, dy, &x, &y);
    playToTable(0, 0, &middleX, &middleY);
    s.steerX = fmaxf(-limitX, fminf(limitX, s.steerX + x - middleX));
    s.steerY = fmaxf(-limitY, fminf(limitY, s.steerY + y - middleY));
    if (stack >= 0) {
        table->stacks[stack].x = s.steerX;
        table->stacks[stack].y = s.steerY;
    } else {
        tableMoveItem(table, playSelectedItem(), s.steerX, s.steerY);
    }
    playShowSelected();
    // For drawing where it would be put
    playToScreen(s.steerX, s.steerY, &screenX, &screenY);
    g_play.touchX = screenX;
    g_play.touchY = fmaxf(BAR_H + (playViewed() >= 0 ? VIEWER_H : 0), fminf(playTableBottom() - 1, screenY));
}

static float *selectedRotation(void)
{
    int stack = playSelectedStack(), item = playSelectedItem();
    return stack >= 0 ? &table->stacks[stack].rotation : item >= 0 ? &table->items[item].rotation : NULL;
}

static void turnSelected(float degrees)
{
    if (s.touch != DRAGGING) {
        if (s.touch != NO_TOUCH)
            return;
        s.touched = g_play.selected;
        if (!canDrag())
            return;
    }
    if (playSelectedStack() >= 0)
        tableRotate(table, playSelectedStack(), degrees);
    else
        tableRotateItem(table, playSelectedItem(), degrees);
    s.turned = g_play.selected;
}

// Makes what was turned straight, if it nearly is.
static void stopTurning(void)
{
    const float *rotation = selectedRotation();
    bool same = s.turned.place == g_play.selected.place && s.turned.index == g_play.selected.index;
    if (rotation && same && fabsf(remainderf(*rotation, 90)) <= TURN_SNAP)
        turnSelected(-remainderf(*rotation, 90));
    s.turned = (Selection){NOTHING, 0};
}

// The Circle Pad moves what is selected on the table, or else the view. With L or R, it turns what is selected, or
// else zooms and turns the view.
static void updateView(const Input *input)
{
    float dx = abs(input->circle.dx) > 20 ? input->circle.dx / 25.0f : 0;
    float dy = abs(input->circle.dy) > 20 ? input->circle.dy / 25.0f : 0;
    bool still = dx == 0 && dy == 0;
    // Anything else that is pressed acts on what is selected, so put it down first.
    bool pressed = (input->held & (SHOULDERS | KEY_TOUCH)) || (input->down & ~CPAD_KEYS);
    s.restFrames = still ? s.restFrames + 1 : 0;
    if (isSteering() && (pressed || s.restFrames >= REST_FRAMES))
        stopSteering();
    if (!(input->held & SHOULDERS)) {
        if (s.turning) // straight, if it nearly is
            for (int angle = -180; angle <= 180; angle += 90)
                if (fabsf(g_play.angle - angle) <= TURN_SNAP)
                    playSetZoom(g_play.zoom, angle);
        s.turning = false;
        if (s.turned.place != NOTHING)
            stopTurning();
        if (still)
            return;
        // What the stylus drags stays under it, so then the table still moves.
        if (s.touch != DRAGGING && (playSelectedStack() >= 0 || playSelectedItem() >= 0)) {
            if (pressed || s.touch != NO_TOUCH)
                return;
            if (!isSteering())
                startSteering();
            if (isSteering())
                steer(dx, -dy);
            return;
        }
        float x, y, middleX, middleY;
        playToTable(dx, -dy, &x, &y);
        playToTable(0, 0, &middleX, &middleY);
        playMoveView(g_play.viewX + x - middleX, g_play.viewY + y - middleY);
        return;
    }
    if (selectedRotation()) {
        if (dx != 0)
            turnSelected(dx / 3);
    } else if (fabsf(dy) > fabsf(dx)) {
        playSetZoom(g_play.zoom * (1 + dy / 250), g_play.angle);
    } else if (dx != 0) {
        playSetZoom(g_play.zoom, g_play.angle + dx / 3);
        s.turning = true;
    }
}

static void switchHand(int direction)
{
    if (table->handCount > 1)
        table->currentHand = (table->currentHand + direction + table->handCount) % table->handCount;
    g_play.handHidden = false;
    playSelectHand(0);
}

// --- Multiplayer ---

// After others have changed the table: what the player has selected or drags may be gone, or no longer be on top.
static void checkSelection(void)
{
    if (g_play.dragging) {
        int stack = playSelectedStack(), item = playSelectedItem();
        bool held = stack >= 0 ? table->stacks[stack].holder == g_play.seat
                               : item >= 0 && table->items[item].holder == g_play.seat;
        if (held && stack >= 0 && stack != table->stackCount - 1)
            tablePutAbove(table, stack, table->stackCount - 1);
        if (!held) {
            g_play.dragging = g_play.holding = false;
            s.touch = NO_TOUCH;
        }
    }
    if (playViewed() < 0)
        g_play.viewing = 0;
    if (playIsThere(g_play.selected))
        return;
    s.tapping = 0; // it was for what is gone
    if (g_play.selected.place == HAND)
        playSelectHand(g_play.selected.index);
    else if (g_play.selected.place == VIEWED && g_play.viewing)
        g_play.selected.index = table->stacks[playViewed()].count - 1;
    else
        g_play.selected = (Selection){NOTHING, 0};
}

static void closeDialog(void)
{
    if (s.dialog == SEARCHING)
        explorerClose();
    s.dialog = NO_DIALOG;
}

// Returns whether the player is at the table.
static bool updateOnline(const Input *input)
{
    Client *client = g_play.client;
    unsigned events = onlineUpdate(table, g_play.dragging && s.secret);
    playOnlineFrame();
    if (client->state == CLIENT_CLOSED) {
        s.leaving = true; // main.c shows the message
        return false;
    }
    if (client->state != CLIENT_PLAYING) {
        NOTICE("Joining the game...   B: cancel");
        s.leaving = input->down & (KEY_B | KEY_START);
        return false;
    }
    if (events & CLIENT_STARTED)
        g_play.notice[0] = '\0';
    if (events & CLIENT_PLAYERS)
        playTellPlayers();
    if (events & CLIENT_UNDONE)
        NOTICE("Somebody else was faster, so your last change was undone");
    if (events & (CLIENT_CHANGED | CLIENT_UNDONE))
        checkSelection();
    if (events & (CLIENT_STARTED | CLIENT_RESTARTED)) {
        closeDialog();
        startOnline();
    }
    if (events & CLIENT_RESTARTED) {
        const CtpPlayer *player = clientPlayer(client, client->restartedBy);
        if (client->restartedBy != g_play.seat)
            NOTICE("%s has restarted the game", player ? player->name : "Somebody");
    }
    if (s.waiting && !s.dialog && s.touch == NO_TOUCH && !g_play.dragging)
        shareDeck();
    return true;
}

bool playUpdate(const Input *input)
{
    if (input->down)
        g_play.notice[0] = '\0';
    if (g_play.rollFrames > 0)
        g_play.rollFrames--;
    if (g_play.client && !updateOnline(input))
        return !s.leaving;
    // Writing takes longer than a frame, so wait for a moment in which nothing moves.
    s.idleFrames = input->held || input->down || abs(input->circle.dx) > 20 || abs(input->circle.dy) > 20
                       ? 0
                       : s.idleFrames + 1;
    if (s.idleFrames == SAVE_FRAMES)
        save();

    updateShoulders(input);
    if (s.dialog) {
        updateDialog(input);
        return !s.leaving;
    }
    updateView(input);
    updateTouch(input);
    if (inputShaken())
        rollAll(-1);
    if (playViewed() < 0)
        g_play.viewing = 0;
    if (s.touch != NO_TOUCH || s.dialog)
        return !s.leaving; // buttons wait, so that the touched card stays the one that moves

    if (input->down & KEY_START) {
        openMenu();
    } else if ((input->down & KEY_B) && (g_play.viewing || g_play.selected.place != NOTHING)) {
        g_play.viewing = 0;
        g_play.selected = (Selection){NOTHING, 0};
    } else if ((input->held & KEY_L) && (input->down & (KEY_DLEFT | KEY_DRIGHT))) {
        switchHand(input->down & KEY_DLEFT ? -1 : 1);
    } else if (input->repeat & (KEY_DLEFT | KEY_DRIGHT)) {
        playSelectNext(input->repeat & KEY_DLEFT ? -1 : 1, 0);
    } else if (input->repeat & (KEY_DUP | KEY_DDOWN)) {
        playSelectNext(0, input->repeat & KEY_DUP ? -1 : 1);
    } else {
        pressButtons(input);
    }
    return !s.leaving;
}

// --- Drawing ---

static void drawDealing(void)
{
    char text[96];
    int deck = tableDeck(table);
    if (deck < 0)
        return;
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, C2D_Color32(0, 0, 0, 0xA0));
    C2D_DrawRectSolid(30, 52, 0.5f, 260, 132, CLR_GOLD_DARK);
    C2D_DrawRectSolid(31, 53, 0.5f, 258, 130, CLR_PANEL);
    drawTextCentered("How many cards?", BOTTOM_W / 2, 68, 0.55f, CLR_TEXT);
    snprintf(text, sizeof text, "from %s", stackTitle(deck));
    drawTextCentered(text, BOTTOM_W / 2, 86, fminf(0.45f, 246 / textWidth(text, 1)), CLR_GOLD_DARK);
    drawButton("-", 40, 98, 78, 32, false);
    drawButton("+", 202, 98, 78, 32, false);
    snprintf(text, sizeof text, "%d", s.dealCount);
    drawTextCentered(text, BOTTOM_W / 2, 114, 0.8f, CLR_TEXT);
    drawButton("B: Cancel", 40, 142, 116, 32, false);
    drawButton("A: Draw", 164, 142, 116, 32, false);
}

// A question with more text than fits a line
static void drawAsking(void)
{
    if (textWidth(s.question, 0.45f) <= 246) {
        drawQuestion(s.question, NULL);
        return;
    }
    drawQuestion("", NULL);
    drawText(s.question, 40, 80, 0.42f, CLR_TEXT, 240);
}

static void drawHelp(void)
{
    static const char *const lines[][2] = {
        {"Drag", "move a card, also to the hand or its tabs"},
        {"Hold and drag", "move the whole stack (or L + drag)"},
        {"Double tap", "flip or turn a card, show a stack, roll a die"},
        {"Circle Pad", "move the selection or table   L / R: turn (or zoom)"},
        {"D-Pad", "select   L + left or right: switch hands"},
        {"A", "draw, take or play the selected card"},
        {"Y", "flip it, or play it face down   L + Y: flip all"},
        {"X", "everything else that can be done with it"},
        {"R", "shuffle a stack, or turn a card   ZL / ZR: hands"},
        {"Die, counter", "L and R: count   X: delete   Y: color"},
        {"", "A: roll, or counter value   ZL: sides   ZR: value"},
        {"B", "deselect   START: the menu"},
        {"Deselected", "A: draw 1   B: draw X   Y: cards   X: decks"},
        {"", "L and R: points   ZL and ZR: hands"},
    };
    drawBackground(TOP_W, 0, SCREEN_H);
    drawText("How to play", 16, 8, 0.65f, CLR_GOLD, 0);
    for (int i = 0; i < 14; i++) {
        drawText(lines[i][0], 16, 27 + i * 14, 0.45f, CLR_GOLD, 0);
        drawText(lines[i][1], 112, 27 + i * 14, 0.45f, CLR_TEXT, 0);
    }
    if (g_play.game->rulesUrl[0]) {
        char text[300];
        snprintf(text, sizeof text, "Rules: %s", g_play.game->rulesUrl);
        drawTextFit(text, 16, 226, 0.42f, CLR_GOLD_DARK, TOP_W - 32);
    }
}

static void drawNotice(void)
{
    if (!g_play.notice[0])
        return;
    float size = fmaxf(0.38f, fminf(0.5f, (TOP_W - 16) / textWidth(g_play.notice, 1)));
    C2D_DrawRectSolid(0, 0, 0.5f, TOP_W, 24, C2D_Color32(0, 0, 0, 0xD0));
    drawTextFit(g_play.notice, 8, 12, size, CLR_SELECTED, TOP_W - 16);
}

void playDrawTop(void)
{
    switch (s.dialog) {
    case LOADING: deckLoadDrawTop(); return;
    case SAVING: deckTextDrawTop(); return;
    case SEARCHING: explorerDrawTop(); return;
    case HELPING: drawHelp(); return;
    default: playDrawClose();
    }
    drawNotice();
}

void playDrawBottom(void)
{
    switch (s.dialog) {
    case LOADING: deckLoadDrawBottom(); return;
    case SAVING: deckTextDrawBottom(); return;
    case SEARCHING: explorerDrawBottom(); return;
    default: playDrawTable();
    }
    if (s.dialog == LIST) {
        listDraw(&s.list);
    } else if (s.dialog == QUESTION) {
        drawAsking();
    } else if (s.dialog == DEALING) {
        drawDealing();
    } else if (s.dialog == HELPING) {
        C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, C2D_Color32(0, 0, 0, 0xA0));
        drawButton("B: Back to the table", 60, 104, 200, 32, true);
    }
}
