// SPDX-License-Identifier: MIT
//
// Games in progress, as files. Standard C only, so it can also be tested on a PC.

#pragma once

#include "table.h"

#define SAVE_MAX_SIZE (64 + TABLE_MAX_CARDS * (7 + 16 + 2) + TABLE_MAX_ITEMS * 12)

// Set in the number of a deck that is not in the pack, but a file of the player (decks.h).
#define SAVE_PLAYER_DECK 0x80000000u

// What there is to save besides the table.
typedef struct {
    uint32_t deck; // decksId() of the one chosen by the player, or PACK_NONE for the game's starting decks
    float viewX, viewY;
} SaveView;

// Fills a buffer of SAVE_MAX_SIZE bytes and returns the length used.
size_t saveEncode(const Table *table, const SaveView *view, const Pack *pack, uint8_t *buffer);

// Restores a table that was cleared with the game's layout. Returns false if the data is damaged or
// belongs to another version of the pack; the table must then be cleared again.
bool saveDecode(Table *table, SaveView *view, const Pack *pack, const uint8_t *data, size_t length);

// The previous file is only replaced once the new one is complete. Reading falls back to that new
// file, in case the power went out in between.
bool saveWrite(const char *path, const uint8_t *data, size_t length);
bool saveRead(const char *path, Table *table, SaveView *view, const Pack *pack, uint8_t *buffer);
bool saveExists(const char *path);
