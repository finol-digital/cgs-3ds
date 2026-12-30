// SPDX-License-Identifier: MIT
//
// The solo card table. The bottom screen shows the table with the hand below it, the top screen a
// close-up of the selected card.

#pragma once

#include "game.h"
#include "input.h"

// Shuffles the game's starting decks and deals the opening hand. Returns NULL, or a message saying
// why the game cannot be played. The game must stay open while playing.
const char *playStart(const Game *game);

bool playUpdate(const Input *input); // false when the player leaves
void playDrawTop(void);
void playDrawBottom(void);
