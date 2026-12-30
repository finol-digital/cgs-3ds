// SPDX-License-Identifier: MIT
//
// The filter menu of the Cards Explorer: a field or buttons for each property of the game.

#pragma once

#include "input.h"
#include "search.h"

typedef enum { FILTER_OPEN, FILTER_CLOSED, FILTER_SEARCH } FilterResult;

// Changes the filters and hideReprints, which must stay valid until it is closed.
void filterOpen(const Game *game, Filters *filters, bool *hideReprints);

// FILTER_SEARCH also closes the menu.
FilterResult filterUpdate(const Input *input);

void filterDrawTop(void);
void filterDrawBottom(void);
