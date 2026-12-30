// SPDX-License-Identifier: MIT
//
// The main menu: the top screen shows the banner of the selected game, the bottom screen a carousel
// of card backs to select a game with, one for each pack on the SD card.

#pragma once

#include "input.h"

#define MENU_DIR "sdmc:/cgs-3ds" // where the packs are
#define MENU_PATH 256

typedef enum { MENU_NONE, MENU_PLAY, MENU_BROWSE } MenuChoice;

// Looks for packs, and loads images for the menu.
void menuFindGames(void);

// Call when coming back to the menu, before closing the pack that images were loaded from.
void menuLoadImages(void);

// Returns what to do with the selected game.
MenuChoice menuUpdate(const Input *input);
const char *menuFile(void); // name of the selected pack in MENU_DIR
void menuSetMessage(const char *message);

void menuDrawTop(void);
void menuDrawBottom(void);
