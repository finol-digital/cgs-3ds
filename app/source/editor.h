// SPDX-License-Identifier: MIT
//
// The Deck Editor: the bottom screen shows the deck above the cards found, the top screen the selected
// card.

#pragma once

#include "game.h"
#include "input.h"

// Starts with the menu to load a deck if there are any. The folder is that of the player's decks of the
// game, and need not exist. The game must stay open until editorClose(). Returns NULL, or a message.
const char *editorOpen(Game *game, const char *folder);
void editorClose(void);

bool editorUpdate(const Input *input); // false when the player leaves
void editorDrawTop(void);
void editorDrawBottom(void);
