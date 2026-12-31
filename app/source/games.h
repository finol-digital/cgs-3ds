// SPDX-License-Identifier: MIT
//
// The Games Management menu: selects or deletes one of the games of the main menu, or looks for new ones. It is shown over the
// main menu or the Cards Explorer.

#pragma once

#include "input.h"

// GAMES_SELECT and GAMES_DELETE are for the game gamesFocused(), and leave the menu open.
typedef enum { GAMES_OPEN, GAMES_CLOSED, GAMES_SELECT, GAMES_DELETE } GamesResult;

// Images must be those of the main menu while this is open.
void gamesOpen(void);

GamesResult gamesUpdate(const Input *input);
int gamesFocused(void);

void gamesDrawTop(void);
void gamesDrawBottom(void);
