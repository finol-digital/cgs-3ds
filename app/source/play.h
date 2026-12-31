// SPDX-License-Identifier: MIT
//
// The card table, for one player or for multiplayer. The bottom screen shows the table with the hand below it, the top screen a
// close-up of the selected card.

#pragma once

#include "game.h"
#include "input.h"

// Continues the game saved in the file, or else starts a new one. The folder is that of the player's decks
// of the game. Returns NULL, or a message saying why the game cannot be played. The game must stay open until
// playClose(). It is saved whenever the player pauses for a moment, and when closing.
//
// If there is a multiplayer game (online.h), joins it instead: the path is not used, and nothing is saved. The
// player also leaves when that game ends.
const char *playStart(Game *game, const char *savePath, const char *deckFolder);
void playClose(void);

bool playUpdate(const Input *input); // false when the player leaves
void playDrawTop(void);
void playDrawBottom(void);
