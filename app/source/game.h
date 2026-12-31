// SPDX-License-Identifier: MIT
//
// An opened pack plus the parts of its metadata the app uses.

#pragma once

#include "pack.h"

#define GAME_TEXT 64
#define GAME_MAX_PROPERTIES 64
#define GAME_MAX_START_DECKS 8
#define GAME_MAX_EXTRAS 32

typedef enum { PROPERTY_TEXT, PROPERTY_INTEGER, PROPERTY_BOOLEAN, PROPERTY_ENUM, PROPERTY_OBJECT } PropertyType;

// A value of an enum property.
typedef struct {
    char key[GAME_TEXT], display[GAME_TEXT];
    uint32_t flag; // what filters use for it
    bool empty;    // stands for no value
} GameChoice;

typedef struct {
    char name[GAME_TEXT], display[GAME_TEXT];
    char displayEmpty[GAME_TEXT]; // the text of cards without a value, not translated
    PropertyType type;
    // Of an enum, including one for no value if displayEmpty is set.
    GameChoice *choices;
    uint32_t choiceCount;
    uint32_t emptyFlag; // of the choice for no value
} GameProperty;

// Cards with this value of a property are listed apart from the main deck.
typedef struct {
    char group[GAME_TEXT], value[GAME_TEXT];
    uint32_t property;
} GameExtra;

typedef struct {
    Pack pack;
    char name[GAME_TEXT], originalName[GAME_TEXT]; // the latter not translated
    float cardWidth, cardHeight; // inches
    uint32_t cardBack;           // image
    uint32_t propertyCount;
    GameProperty properties[GAME_MAX_PROPERTIES];
    bool cardNameIsUnique; // more cards of the same name are reprints

    // How decks are saved
    bool deckIdIsSet; // cards with the same name are told apart by set, instead of by id
    int extraCount;
    GameExtra extras[GAME_MAX_EXTRAS];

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

// The name is in the given language if possible.
const char *gameReadCover(GameCover *cover, const char *path, const char *language);

// Returns NULL, or a message saying why the game cannot be used.
const char *gameOpen(Game *game, const char *path, const char *language);

// Shows the game in another language, or in the closest one it has. No other thread may read from the
// pack meanwhile, and names of properties and choices change.
void gameSetLanguage(Game *game, const char *language);
void gameClose(Game *game);
