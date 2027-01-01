// SPDX-License-Identifier: MIT
//
// An opened pack plus the parts of its metadata the app uses.

#pragma once

#include "pack.h"

#define GAME_TEXT 64
#define GAME_ID 128
#define GAME_URL 680
#define GAME_MAX_PROPERTIES 64
#define GAME_MAX_START_DECKS 8
#define GAME_MAX_EXTRAS 32
#define GAME_MAX_ZONES 32
#define GAME_MAX_BOARDS 32
#define GAME_MAX_POSITIONS 64
#define GAME_MAX_PLAY_CARDS 16
#define GAME_MAX_SEATS 10
#define GAME_QUERY 256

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
    char title[GAME_TEXT]; // of the group, translated
    uint32_t property;
    int source; // which one of the pack's metadata it is
} GameExtra;

// Whether players of a multiplayer game use the same deck.
typedef enum { DECK_SHARED, DECK_ASKED, DECK_INDIVIDUAL } DeckSharing;

// What a double tap does to a card on the table.
typedef enum { ACTION_FLIP, ACTION_MOVE, ACTION_ROTATE, ACTION_TAP, ACTION_DISCARD } CardAction;

// Positions are in inches from the middle of the play mat, with y growing downwards and rotations
// clockwise, unlike in the game's data.
typedef enum { ZONE_ROW, ZONE_COLUMN, ZONE_DICE } ZoneKind;
typedef enum { FACE_ANY, FACE_DOWN, FACE_UP } ZoneFace;
typedef struct {
    char title[GAME_TEXT]; // translated; may be empty
    ZoneKind kind;
    float x, y, width, height, rotation;
    ZoneFace face;
    float cardRotation; // that cards get, or 0 to keep that of the zone
    CardAction action;
    int source; // which one of the pack's metadata it is
} GameZone;

// A picture that is put on the table along with a card's deck.
typedef struct {
    char card[GAME_TEXT]; // id
    uint32_t image;
    float x, y, width, height; // of its center
} GameBoard;

// A card that is put into play when its deck is loaded.
typedef struct {
    char query[GAME_QUERY]; // of search.h
    int deck; // 1 for the first deck that is loaded and so on, or 0 for all
    float x, y, rotation;
} GamePlayCard;

typedef struct {
    Pack pack;
    char id[GAME_ID];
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

    float matWidth, matHeight, gridX, gridY; // inches; without a grid, gridX and gridY are 0
    uint32_t playMat;                        // image, or PACK_NONE
    float rotation;                          // degrees that turning a card adds
    CardAction action;
    float cardRotation;                      // degrees that cards have on the table at first
    int cardRotationProperty;                // the one that has it instead, or -1
    char deckName[GAME_TEXT];                // of decks on the table, translated; empty for their own name
    char rulesUrl[256];
    int zoneCount, boardCount, positionCount, playCardCount;
    GameZone zones[GAME_MAX_ZONES];
    GameBoard boards[GAME_MAX_BOARDS];
    struct { float x, y; } positions[GAME_MAX_POSITIONS]; // where decks go, in the order they are loaded
    GamePlayCard playCards[GAME_MAX_PLAY_CARDS];
    DeckSharing sharing;
    int seatCount;
    float seatRotations[GAME_MAX_SEATS]; // how far the view of each player is turned clockwise
    int startHand;                           // cards
    int startPoints;
    int startDeckCount;
    uint32_t startDecks[GAME_MAX_START_DECKS]; // decks of the pack
} Game;

// What the main menu shows of a game. Holds no open file or allocated memory.
typedef struct {
    char id[GAME_ID];
    char name[GAME_TEXT];
    char url[GAME_URL]; // of its cgs.json, to update it. Empty if that is not known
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
