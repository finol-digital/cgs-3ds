// SPDX-License-Identifier: MIT
//
// The solo card table. The bottom screen shows the table with the hand below it, the top screen a
// close-up of the selected card.

#pragma once

#include "game.h"
#include "input.h"

// Continues the game saved in the file, or else shuffles the starting decks and deals the opening
// hand. The folder is that of the player's decks of the game. Returns NULL, or a message saying why the game cannot be played. The game must stay open
// while playing. It is saved whenever the player pauses for a moment, and when leaving.
const char *playStart(const Game *game, const char *savePath, const char *deckFolder);

bool playUpdate(const Input *input); // false when the player leaves
bool playSave(void);
void playDrawTop(void);
void playDrawBottom(void);
