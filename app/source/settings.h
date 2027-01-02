// SPDX-License-Identifier: MIT
//
// What the player has chosen, kept on the SD card.

#pragma once

#include "game.h"

#include <stdbool.h>

#define SETTINGS_MAX_GAMES 32

typedef struct {
    char language[16]; // such as pt-BR; empty for that of the console
    bool hideReprints;
    char selectedGame[256]; // file name of its pack; empty before one is selected

    // For the table, with the meanings and defaults of those of CGS
    char playerName[32];
    bool autoStack;   // cards that are put on each other become a stack
    bool viewStacks;  // a double tap on a stack shows its cards
    bool rollDice;    // a double tap on a die rolls it
    bool shakeDice;   // shaking the console rolls all dice
    bool showActions; // as buttons while something is selected
    int overlap;      // of cards in rows: 0 is none, 1 some, 2 much
    int pieceSize;    // of dice and counters: 0 to 2
    int dieSides;     // of new dice
    char alwaysLoad[SETTINGS_MAX_GAMES][GAME_ID]; // games whose start decks are loaded without asking
} Settings;

extern Settings g_settings;

// Reads the file, or uses the defaults. The user interface must be initialized.
void settingsLoad(const char *path);
void settingsSave(void); // does nothing if nothing has changed

// Returns false if the console has no font for it. English is then used instead.
bool settingsSetLanguage(const char *language);
bool settingsHasFont(void);

// Whether a game's start decks are loaded without asking.
bool settingsAlwaysLoads(const char *game);
void settingsSetAlwaysLoad(const char *game, bool always);

// The language to show games in.
const char *settingsLanguage(void);
