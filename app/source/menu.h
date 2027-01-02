// SPDX-License-Identifier: MIT
//
// The main menu: the top screen shows the banner of the selected game, the bottom screen a carousel
// of card backs to select a game with, one for each pack on the SD card.

#pragma once

#include "input.h"

#define MENU_DIR "sdmc:/cgs-3ds" // where the packs are
#define MENU_PATH 256

typedef enum { MENU_NONE, MENU_PLAY, MENU_BROWSE, MENU_EDIT, MENU_MULTIPLAYER, MENU_GAMES } MenuChoice;

// Looks for packs, and loads images for the menu. At first, the game of menuSaveSelected is selected.
void menuFindGames(void);

// Call when coming back to the menu, before closing the pack that images were loaded from.
void menuLoadImages(void);

// Returns what to do with the selected game, or MENU_GAMES to open Games Management.
MenuChoice menuUpdate(const Input *input);

int menuCount(void);
int menuSelected(void);
void menuSelect(int game);
void menuSaveSelected(void); // for the next start of the app
int menuFind(const char *id); // the game with the id, or -1. Prefers the selected one
int menuFindUrl(const char *url); // the game with this URL, or -1
const char *menuName(int game);
const char *menuUrl(int game); // of its cgs.json, or ""
const char *menuFile(int game); // name of the pack in MENU_DIR
void menuSetMessage(const char *message);

// The banner of a game, or its name, on the top screen.
void menuDrawCover(int game);

void menuDrawTop(void);
void menuDrawBottom(void);
