// SPDX-License-Identifier: MIT
//
// The state of a card table: stacks of cards, the player's hands, dice and counters. A single card is a
// stack of one. Standard C only, so it can also be tested on a PC.
//
// Positions are of centers, in inches from the middle of the play mat; x grows to the right and y
// downwards. Rotations are clockwise degrees. Stacks are numbered from the bottommost to the
// topmost, so functions that reorder them return the new number of the stack they worked on.
// Stacks also have an id that stays the same, as do dice and counters. No two of either share one.

#pragma once

#include "game.h"

#define TABLE_MAX_CARDS 1000
#define TABLE_MAX_ITEMS 64
#define TABLE_MAX_HANDS 2
#define TABLE_MAX_SIDES 999
#define TABLE_MIN_COUNTER -999
#define TABLE_MAX_COUNTER 9999
#define TABLE_MAX_POINTS 99999
#define TABLE_NAMES 64
#define TABLE_NAME 64

enum { TABLE_WHITE, TABLE_RED, TABLE_GREEN, TABLE_BLUE, TABLE_GRAY, TABLE_COLORS }; // of dice and counters

typedef struct {
    uint32_t card; // in the pack
    int16_t below; // next card down in the stack, or -1
    bool faceUp;   // in a hand. In a stack, that of the stack counts
} TableCard;

typedef struct {
    float x, y, rotation;
    int16_t top, count;
    bool faceUp;  // whether its top card is, whichever that is
    int16_t zone; // the row or column the card lies in, or -1. Those have one card each
    int16_t name; // in names, or -1
    uint32_t id;
    // For multiplayer
    uint8_t holder;   // the player who is moving it, counted from 1, or 0
    uint8_t shuffles; // counts them, to tell the others
    uint32_t version; // when it last changed, on the server
} TableStack;

// A die, or a counter if it has no sides.
typedef struct {
    float x, y, rotation; // as the player sees it, however the view is turned
    int16_t sides, value;
    uint8_t color;
    uint8_t rolls;  // counts them
    uint8_t holder; // as of a stack
    uint32_t id, version;
} TableItem;

typedef struct {
    int count;
    int16_t cards[TABLE_MAX_CARDS];
} TableHand;

typedef struct {
    float cardWidth, cardHeight, matWidth, matHeight;
    float gridX, gridY; // stacks are dropped on multiples of this, unless it is 0
    const GameZone *zones; // must stay as long as the table
    int zoneCount;
    // Settings, which may change at any time
    bool keepSingle; // a single card on the table does not become a stack when another is put on it
    float rowStep;   // between the cards of a full row, in widths of a card
    float facing;    // the rotation of what is upright for the player
    bool ownDeck;    // cards are only dealt from the deck the player has chosen
} TableLayout;

typedef struct {
    TableLayout layout;
    uint64_t random;
    uint32_t nextId, deck; // the id of the stack that cards are dealt from, or 0
    int points, decksLoaded;
    uint32_t boards; // bits of those of the game that are on the table
    int cardCount, stackCount, itemCount, handCount, currentHand;
    TableCard cards[TABLE_MAX_CARDS];
    TableStack stacks[TABLE_MAX_CARDS];
    TableHand hands[TABLE_MAX_HANDS];
    TableItem items[TABLE_MAX_ITEMS]; // lie above all cards
    char names[TABLE_NAMES][TABLE_NAME];
} Table;

void tableClear(Table *table, const TableLayout *layout, uint64_t seed); // leaves one empty hand
void tableArrange(Table *table); // after the layout has changed, or the zones of cards

// Adds cards of the pack as a stack, the first one on top. Returns the stack, or -1 if there are none or
// they do not fit.
int tableAddCards(Table *table, const uint32_t *cards, int count, bool faceUp, float x, float y);

int tableFind(const Table *table, uint32_t id); // the stack, or -1
int tableDeck(const Table *table);              // to deal from: the current deck, else the lowest stack unless ownDeck, or -1
const char *tableName(const Table *table, int stack); // "" if it has none
void tableSetName(Table *table, int stack, const char *name);

void tableShuffle(Table *table, int stack);
void tableRotate(Table *table, int stack, float degrees);
void tableTap(Table *table, int stack, float degrees); // or straight again

// Where a card is, or can be moved to.
typedef enum { ON_STACK, IN_HAND, IN_ZONE, ON_TABLE } PlaceKind;
typedef struct {
    PlaceKind kind;
    int index;    // of the stack, hand or zone
    int position; // the number of cards above it in a stack, or before it in a hand or zone. -1 for the end
    float x, y, rotation; // ON_TABLE, for a new stack above all others. It is not put on the grid
} TablePlace;

// The card at a place ON_STACK or IN_HAND, as an index of table->cards.
int tableCardAt(const Table *table, TablePlace place);

// Whether the card at such a place is face up. All cards of a stack are as the stack is, so flipping one flips it.
bool tableFaceUp(const Table *table, TablePlace place);
void tableFlip(Table *table, TablePlace place);

// Cards take the face of the stack they are put on, or the one a zone asks for. They are turned face up when
// they come into a hand, but stay as they are from one hand to another. Stacks without cards are
// removed. Returns where the card is now, which is never IN_ZONE or ON_TABLE.
TablePlace tableMove(Table *table, TablePlace from, TablePlace to);
void tableMoveAll(Table *table, int stack, int hand, int position); // a stack into a hand
void tableDelete(Table *table, TablePlace place);
void tableDeleteStack(Table *table, int stack);
int tableDeal(Table *table, int stack, int hand, int count); // returns how many there were

// Takes the top card off as a stack of its own, above all others. Raises a stack of one. Both take the
// card out of its zone.
int tableSplitTop(Table *table, int stack);
int tableRaise(Table *table, int stack);

// Moves a stack to just above another one, or below all if that is -1.
void tablePutAbove(Table *table, int stack, int below);
// Replaces the cards of a stack; of the given ones only the card counts, and the face of the first one. Returns false if they do not fit.
bool tableSetCards(Table *table, int stack, const TableCard *cards, int count);
// Adds a stack above all others as it is, but with these cards. Returns false if there is no room.
bool tableAddStack(Table *table, const TableStack *stack, const TableCard *cards, int count);

// Puts a stack that was moved down: on another stack or into a zone if it is over one, or else on the grid
// inside the mat. tableDropTarget() tells where: ON_STACK, IN_ZONE or ON_TABLE.
TablePlace tableDropTarget(const Table *table, int stack);
int tableDrop(Table *table, int stack);

// Puts one stack on top of the other. Returns the new number of the lower one.
int tableStackOn(Table *table, int stack, int target);

// The topmost stack at a point, or -1. The topmost zone of the given kinds, as bits, or -1.
int tableStackAt(const Table *table, float x, float y);
int tableZoneAt(const Table *table, float x, float y, unsigned kinds);
int tableZoneCards(const Table *table, int zone);

// A place for a card in the area that covers nothing else, in reading order. Returns false if there is none.
bool tableFindSpace(const Table *table, float left, float top, float right, float bottom, float *x, float *y);

bool tableAddHand(Table *table);
void tableRemoveHand(Table *table, int hand); // with its cards

// Adds a die, or a counter if sides is 0. Returns its index, or -1 if there are too many.
int tableAddItem(Table *table, int sides, int value, int color, float x, float y);
int tableFindItem(const Table *table, uint32_t id); // its index, or -1
void tableRemoveItem(Table *table, int item);
void tableMoveItem(Table *table, int item, float x, float y); // stays inside the mat
void tableRotateItem(Table *table, int item, float degrees);
void tableRoll(Table *table, int item);
void tableSetSides(Table *table, int item, int sides);
void tableSetValue(Table *table, int item, int value); // goes no further than it can
// Adds another counter that the given one covers to it. Returns its new index.
int tableMergeCounter(Table *table, int item);
int tableSum(const Table *table, int zone, int *count); // of the dice in a zone
