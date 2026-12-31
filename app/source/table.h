// SPDX-License-Identifier: MIT
//
// The state of a card table: stacks of cards, and the player's hand. A single card is a stack of
// one. Standard C only, so it can also be tested on a PC.
//
// Positions are of centers, in inches from the middle of the play mat; x grows to the right and y
// downwards. Rotations are clockwise degrees. Stacks are numbered from the bottommost to the
// topmost, so functions that reorder them return the new number of the stack they worked on.

#pragma once

#include "pack.h"

#define TABLE_MAX_CARDS 1000
#define TABLE_MAX_ITEMS 24
#define TABLE_MAX_SIDES 100
#define TABLE_MIN_COUNTER -999
#define TABLE_MAX_COUNTER 9999

typedef struct {
    uint32_t card; // in the pack
    int16_t below; // next card down in the stack, or -1
    bool faceUp;
} TableCard;

typedef struct {
    float x, y, rotation;
    int16_t top, count;
} TableStack;

// A die, or a counter if it has no sides.
typedef struct {
    float x, y;
    int16_t sides, value;
} TableItem;

typedef struct {
    float cardWidth, cardHeight, matWidth, matHeight;
    float gridX, gridY; // stacks are dropped on multiples of this
} TableLayout;

typedef struct {
    TableLayout layout;
    uint64_t random;
    int cardCount, stackCount, handCount, itemCount;
    TableCard cards[TABLE_MAX_CARDS];
    TableStack stacks[TABLE_MAX_CARDS];
    int16_t hand[TABLE_MAX_CARDS]; // always face up
    TableItem items[TABLE_MAX_ITEMS]; // lie above all cards
} Table;

void tableClear(Table *table, const TableLayout *layout, uint64_t seed);

// The number of cards in a deck of the pack, or 0 if there are too many for a table.
int tableDeckSize(const Pack *pack, uint32_t deck);

// Adds a deck of the pack as a face-down stack, in the deck's order. Returns the stack, or -1 if
// the deck is empty or does not fit.
int tableAddDeck(Table *table, const Pack *pack, uint32_t deck, float x, float y);

// The same with a list of cards of the pack.
int tableAddCards(Table *table, const uint32_t *cards, int count, float x, float y);

void tableShuffle(Table *table, int stack);
void tableFlipTop(Table *table, int stack);
void tableTurnOver(Table *table, int stack); // the whole stack, so its bottom card ends up on top
void tableRotate(Table *table, int stack, float degrees);

// Takes the top card off as a stack of its own, above all others. Raises a stack of one.
int tableSplitTop(Table *table, int stack);
int tableRaise(Table *table, int stack);

// Puts a stack that was moved down: on the grid, inside the mat, and onto another stack if it is
// close to one. tableDropTarget() returns that stack, or -1.
int tableDropTarget(const Table *table, int stack);
int tableDrop(Table *table, int stack);

// Moves the top card, or all cards, to the hand, before the card at the given index. The stack is
// removed when it has no cards left.
void tableDraw(Table *table, int stack, int index);
void tableTakeAll(Table *table, int stack, int index);

// Moves a card from the hand to a new stack above all others.
int tablePlay(Table *table, int index, bool faceUp, float x, float y);

// The topmost stack at a point, or -1.
int tableStackAt(const Table *table, float x, float y);

// Adds a die, or a counter if sides is 0. Returns its index, or -1 if there are too many.
int tableAddItem(Table *table, int sides, int value, float x, float y);
void tableRemoveItem(Table *table, int item);
void tableMoveItem(Table *table, int item, float x, float y); // stays inside the mat
void tableRoll(Table *table, int item);
void tableSetSides(Table *table, int item, int sides);
void tableCount(Table *table, int item, int change);
