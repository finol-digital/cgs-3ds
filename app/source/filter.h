// SPDX-License-Identifier: MIT
//
// The filter menu of the Cards Explorer: a field or buttons for each property of the game.

#pragma once

#include "input.h"
#include "search.h"

typedef enum { FILTER_OPEN, FILTER_CLOSED, FILTER_SEARCH, FILTER_LANGUAGE } FilterResult;

// Changes the filters, which must stay valid until it is closed, and the settings.
void filterOpen(const Game *game, Filters *filters);

// Call after the names of properties have changed.
void filterLayout(void);

// FILTER_SEARCH also closes the menu. FILTER_LANGUAGE does not, but the game has to change its language.
FilterResult filterUpdate(const Input *input);

void filterDrawTop(void);
void filterDrawBottom(void);
