// SPDX-License-Identifier: MIT
//
// The Deck Load Menu: loads, edits, writes or deletes the decks of a game.

#pragma once

#include "decks.h"
#include "input.h"

// The reprints are those of a Search.
void deckLoadOpen(const Game *game, const bool *reprint, const char *folder);

// LOAD_DONE fills the deck, what is missing of it, and which of the built-in decks it is or PACK_NONE.
typedef enum { LOAD_OPEN, LOAD_CLOSED, LOAD_DONE } LoadResult;
LoadResult deckLoadUpdate(const Input *input, Deck *deck, DeckMissing *missing, u32 *builtIn);

void deckLoadDrawTop(void);
void deckLoadDrawBottom(void);
