// SPDX-License-Identifier: MIT
//
// The search bar with its filter menu, and the cards found, for the Cards Explorer and the Deck Editor.

#pragma once

#include "input.h"
#include "search.h"

#define FINDER_FUNNEL_W 36 // the button for the filters, at the right of the search bar

typedef struct {
    Game *game;
    Search search;
    Filters filters;
    char query[SEARCH_QUERY]; // in the search bar
    u32 *cards;
    int count;
    bool filtering; // the menu is open
} Finder;

// Finds all cards. Returns false if there is not enough memory. Closing one that is not open is fine.
bool finderOpen(Finder *finder, Game *game);
void finderClose(Finder *finder);

// Asks for what to search. Returns whether other cards may be found now.
bool finderType(Finder *finder);

// While filtering, the menu takes all input and both screens. The update returns the same as finderType.
void finderFilter(Finder *finder);
bool finderUpdate(Finder *finder, const Input *input);

void finderDrawBar(const Finder *finder, float x, float y, float width, float height);
