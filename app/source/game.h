// SPDX-License-Identifier: MIT
//
// An opened pack plus the parts of its metadata the app uses.

#pragma once

#include "pack.h"

#define GAME_TEXT 64
#define GAME_MAX_PROPERTIES 32
#define GAME_MAX_START_DECKS 8

typedef struct {
    Pack pack;
    char name[GAME_TEXT];
    float cardWidth, cardHeight; // inches
    uint32_t cardBack;           // image
    uint32_t propertyCount;
    char properties[GAME_MAX_PROPERTIES][GAME_TEXT]; // names to show

    float matWidth, matHeight, gridX, gridY; // inches
    float rotation;                          // degrees that turning a card adds
    bool rotateByDefault;                    // double tap rotates a card, instead of flipping it
    int startHand;                           // cards
    int startPoints;
    int startDeckCount;
    uint32_t startDecks[GAME_MAX_START_DECKS]; // decks of the pack
} Game;

// What the main menu shows of a game. Holds no open file or allocated memory.
typedef struct {
    char name[GAME_TEXT];
    float cardWidth, cardHeight; // inches
    bool hasCardBack, hasBanner;
    PackImage cardBack, banner;
    PackSection thumbs, zooms; // of the pack, where the images are
} GameCover;

const char *gameReadCover(GameCover *cover, const char *path);

// Returns NULL, or a message saying why the game cannot be used.
const char *gameOpen(Game *game, const char *path);
void gameClose(Game *game);
