// SPDX-License-Identifier: MIT
//
// The Cards Explorer: the bottom screen shows the cards found, the top screen the selected one.

#pragma once

#include "game.h"
#include "input.h"

// The game must stay open until explorerClose(). Returns NULL, or a message.
const char *explorerOpen(const Game *game);
void explorerClose(void);

// Returns false to go back to the main menu.
bool explorerUpdate(const Input *input);

void explorerDrawTop(void);
void explorerDrawBottom(void);
