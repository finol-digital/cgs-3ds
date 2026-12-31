// SPDX-License-Identifier: MIT
//
// The Deck Save Menu, and the one to edit a deck as text: a name, and the text of the deck.

#pragma once

#include "decks.h"
#include "input.h"

// To save a deck. A file with its own name, which may be empty, is replaced without asking.
void deckTextSave(const Game *game, const bool *reprint, const char *folder, const Deck *deck, const char *ownName);

// To edit a text, which is copied.
void deckTextEdit(const Game *game, const char *folder, const char *name, const char *text);

typedef enum { TEXT_OPEN, TEXT_CLOSED, TEXT_SAVED } TextResult;
TextResult deckTextUpdate(const Input *input);
const char *deckTextName(void); // of the saved file
const char *deckTextEdited(void); // the saved text if it is no longer that of the deck to save, or NULL

void deckTextDrawTop(void);
void deckTextDrawBottom(void);
