// SPDX-License-Identifier: MIT
//
// The Games Management menu: selects, updates or deletes one of the games of the main menu, or adds new
// ones. It is shown over the main menu or the Cards Explorer.

#pragma once

#include "input.h"

// GAMES_SELECT, GAMES_DELETE and GAMES_UPDATE are for the game gamesFocused(), and leave the menu open. So does
// GAMES_BROWSE, for the games on CGS Games, and GAMES_DOWNLOAD, for the one at gamesUrl().
typedef enum {
    GAMES_OPEN,
    GAMES_CLOSED,
    GAMES_SELECT,
    GAMES_DELETE,
    GAMES_UPDATE,
    GAMES_BROWSE,
    GAMES_DOWNLOAD,
} GamesResult;

// Images must be those of the main menu while this is open.
void gamesOpen(void);

GamesResult gamesUpdate(const Input *input);
int gamesFocused(void);
void gamesFocus(int game);
const char *gamesUrl(void); // as it was typed

void gamesDrawTop(void);
void gamesDrawBottom(void);
