// SPDX-License-Identifier: MIT
//
// A deck: cards of a game in some order, and its text as CGS saves it, with one kind of card per line:
//   <quantity> [<id>] <name> <<back id>> (<set code>)
// All but the name (or id) are optional. Lines starting with # or // are comments.
// Standard C only, so it can also be tested on a PC.

#pragma once

#include "game.h"
#include "table.h"

#define DECK_NAME 96
#define DECK_UNTITLED "Untitled"
#define DECK_MAX_CARDS TABLE_MAX_CARDS
#define DECK_MAX_MISSING 8 // kinds of cards that are listed

typedef struct {
    char name[DECK_NAME];
    int count;
    uint32_t cards[DECK_MAX_CARDS]; // in the pack
} Deck;

// What could not be read of a deck's text.
typedef struct {
    int count, kinds; // of all missing cards; only the first kinds are listed
    int excess;       // cards left out because the deck was full
    struct {
        char name[GAME_TEXT];
        int count;
    } list[DECK_MAX_MISSING];
} DeckMissing;

// Puts a card before the one at the index. Returns false if the deck is full.
bool deckInsert(Deck *deck, int index, uint32_t card);
void deckRemove(Deck *deck, int index);

// Replaces the cards, but not the name.
void deckRead(Deck *deck, const Game *game, const char *text, DeckMissing *missing);
void deckReadBuiltIn(Deck *deck, const Game *game, uint32_t builtIn, DeckMissing *missing);

// Which of the game's extras a card belongs to, or -1 for the main deck. Those of a group are all the first of it.
int deckExtra(const Game *game, uint32_t card);

// The reprints are those of a Search. Returns false if the text does not fit.
bool deckWrite(const Deck *deck, const Game *game, const bool *reprint, char *text, size_t size);

// Whether the cards are the same when saved, which does not keep all of their order.
bool deckSame(const Deck *a, const Deck *b, const Game *game);
