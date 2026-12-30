// SPDX-License-Identifier: MIT
//
// An opened pack plus the parts of its metadata the app uses.

#pragma once

#include "pack.h"

#define GAME_TEXT 64
#define GAME_MAX_PROPERTIES 64
#define GAME_MAX_START_DECKS 8

typedef enum { PROPERTY_TEXT, PROPERTY_INTEGER, PROPERTY_BOOLEAN, PROPERTY_ENUM, PROPERTY_OBJECT } PropertyType;

// A value of an enum property.
typedef struct {
    char key[GAME_TEXT], display[GAME_TEXT];
    uint32_t flag; // what filters use for it
} GameChoice;

typedef struct {
    char name[GAME_TEXT], display[GAME_TEXT];
    char displayEmpty[GAME_TEXT]; // shown if a card has no value
    PropertyType type;
    // Of an enum, including one for no value if displayEmpty is set.
    GameChoice *choices;
    uint32_t choiceCount;
    uint32_t emptyFlag; // of the choice for no value
} GameProperty;

typedef struct {
    Pack pack;
    char name[GAME_TEXT];
    float cardWidth, cardHeight; // inches
    uint32_t cardBack;           // image
    uint32_t propertyCount;
    GameProperty properties[GAME_MAX_PROPERTIES];
    bool cardNameIsUnique; // more cards of the same name are reprints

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
