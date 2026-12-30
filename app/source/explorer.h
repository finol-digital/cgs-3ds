// SPDX-License-Identifier: MIT
//
// The Cards Explorer: the bottom screen shows the cards found, the top screen the selected one.

#pragma once

#include "game.h"
#include "input.h"

// The game must stay open until explorerClose(). Returns NULL, or a message.
const char *explorerOpen(Game *game);
void explorerClose(void);

// EXPLORER_CLOSED is to go back to the main menu, EXPLORER_GAMES to open Games Management.
typedef enum { EXPLORER_OPEN, EXPLORER_CLOSED, EXPLORER_GAMES } ExplorerResult;
ExplorerResult explorerUpdate(const Input *input);

void explorerDrawTop(void);
void explorerDrawBottom(void);
