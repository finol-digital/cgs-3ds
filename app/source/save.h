// SPDX-License-Identifier: MIT
//
// Games in progress, as files. Standard C only, so it can also be tested on a PC.

#pragma once

#include "table.h"

#define SAVE_HANDS 6 // that a saved table can have; there used to be more
#define SAVE_MAX_SIZE \
    (128 + TABLE_MAX_CARDS * (7 + 18 + 2) + TABLE_MAX_ITEMS * 13 + SAVE_HANDS * 2 + TABLE_NAMES * (TABLE_NAME + 1))

// What there is to save besides the table.
typedef struct {
    float viewX, viewY;
    float zoom, angle; // zoom is 0 in saves of older versions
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
void saveDelete(const char *path);
