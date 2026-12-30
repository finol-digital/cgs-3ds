// SPDX-License-Identifier: MIT
//
// Finds cards the way CGS does, with the same queries:
//   red dragon        words in the name, in any order
//   id:x  set:x       part of the card's id or set code
//   rules:draw        part of the text of a property
//   power>=2 power<=4 a number
//   is:foil not:foil  true or false
//   suit=5            any of the enum values with these flags (1 and 4)
// Quotes keep words together: rules:"draw a card". Case only matters for the names of properties.
// Words and text are looked for in both the game's own text and the current language.
// Standard C only, so it can also be tested on a PC.

#pragma once

#include "game.h"

#define SEARCH_TEXT 64
#define SEARCH_QUERY 512
#define SEARCH_MAX_TERMS 64

typedef enum { TERM_TEXT, TERM_BOOLEAN, TERM_MINIMUM, TERM_MAXIMUM, TERM_ENUM } TermKind;

// A condition on a property.
typedef struct {
    TermKind kind;
    char property[GAME_TEXT];
    char text[SEARCH_TEXT];
    int32_t number; // 0 or 1 for a boolean, flags for an enum
} Term;

typedef struct {
    char name[SEARCH_TEXT * 2], id[SEARCH_TEXT], set[SEARCH_TEXT];
    char back[SEARCH_TEXT]; // kept in the query, but CGS does not filter by it
    int termCount;
    Term terms[SEARCH_MAX_TERMS];
} Filters;

void filtersParse(Filters *filters, const char *query);
void filtersFormat(const Filters *filters, char *query, size_t size);

// The condition on a property, or NULL if there is none.
Term *filtersFind(Filters *filters, TermKind kind, const char *property);
// Like filtersFind, but adds it. Returns NULL if there are too many.
Term *filtersAdd(Filters *filters, TermKind kind, const char *property);
void filtersRemove(Filters *filters, TermKind kind, const char *property);

typedef struct {
    const Game *game;
    uint32_t *cards; // all, in the order of the game's data
    bool *reprint;   // by card: another card with this name, or the same card with another back
} Search;

bool searchOpen(Search *search, const Game *game);
void searchClose(Search *search);

// Writes the cards found, in the order of the game's data. Results needs room for all cards.
int searchCards(const Search *search, const Filters *filters, bool hideReprints, uint32_t *results);
