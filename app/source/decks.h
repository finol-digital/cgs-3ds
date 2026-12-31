// SPDX-License-Identifier: MIT
//
// The decks of a game: those the player saved, as text files in a folder of the game, and the built-in
// ones of its pack.

#pragma once

#include "deck.h"

#define DECKS_MAX 256
#define DECKS_TEXT 0xC000 // bytes of a deck's text, at most

typedef struct {
    char name[DECK_NAME];
    uint32_t builtIn; // in the pack, or PACK_NONE for a file
} DeckEntry;

// Lists the player's decks by name, then the built-in ones. Returns how many there are.
int decksFind(const Game *game, const char *folder, DeckEntry entries[DECKS_MAX]);
const char *decksTitle(const Game *game, const DeckEntry *entry); // in the current language

// Identifies a deck in saved games, also after decks were added or removed.
uint32_t decksId(const DeckEntry *entry);

// Returns NULL, or a message.
const char *decksLoad(const Game *game, const char *folder, const DeckEntry *entry, Deck *deck, DeckMissing *missing);

// Replaces what a file name cannot have. The name must have room for DECK_NAME bytes.
void decksSafeName(char *name);

bool decksExists(const char *folder, const char *name);
const char *decksReadText(const char *folder, const char *name, char text[DECKS_TEXT]); // NULL, or a message
bool decksWriteText(const char *folder, const char *name, const char *text);
bool decksDelete(const char *folder, const char *name);
void decksDeleteAll(const char *folder);
