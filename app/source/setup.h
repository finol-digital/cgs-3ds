// SPDX-License-Identifier: MIT
//
// Puts decks on the table where the game wants them: a shuffled main deck, a stack for each group of extra
// cards, the boards that belong to them, and the cards that start in play. Standard C only.

#pragma once

#include "deck.h"
#include "search.h"

#define SETUP_MAX_PLAYS 32

typedef struct {
    float left, top, right, bottom; // of the part of the table to use if the game does not say where
    int seat;       // of the player in multiplayer, counted from 1, or 0
    float rotation; // that decks get
} SetupArea;

// A card that starts in play.
typedef struct {
    uint32_t stack; // id
    uint32_t card;  // in the pack
    int place;      // of the card in the table's cards, only until the table changes
    const GamePlayCard *play;
} SetupPlay;

typedef struct {
    int stackCount, playCount;
    uint32_t stacks[1 + GAME_MAX_EXTRAS]; // ids; the first is the main deck, if it has cards
    SetupPlay plays[SETUP_MAX_PLAYS];     // to ask for, then setupPlay()
} Setup;

TableLayout setupLayout(const Game *game);

// Returns false if the deck is empty or does not fit. The main deck becomes the one to deal from.
bool setupDeck(Setup *setup, Table *table, const Game *game, const Search *search, const Deck *deck, SetupArea area);
// For a player who shares a deck that is on the table: finds the cards that start in play.
void setupShared(Setup *setup, const Table *table, const Game *game, const Search *search, int stack, int seat);
void setupPlay(const Setup *setup, Table *table);

// How cards lie on the table at first, or 0 to keep them as they are.
float setupRotation(const Game *game, uint32_t card);
