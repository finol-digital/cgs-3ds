// SPDX-License-Identifier: MIT
//
// File layout, little-endian: "CGSS", version, checksum of the rest, the pack's hash, then the
// fields in the order of saveEncode().

#include "save.h"

#include <math.h>
#include <string.h>

#define VERSION 1
#define HEADER 12

typedef struct {
    uint8_t *at;
} Writer;

typedef struct {
    const uint8_t *at, *end;
    bool failed;
} Reader;

static void put(Writer *w, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; i++)
        *w->at++ = value >> (8 * i);
}

static void putFloat(Writer *w, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    put(w, bits, 4);
}

static uint32_t get(Reader *r, int bytes)
{
    uint32_t value = 0;
    if (r->end - r->at < bytes) {
        r->failed = true;
        return 0;
    }
    for (int i = 0; i < bytes; i++)
        value |= (uint32_t)*r->at++ << (8 * i);
    return value;
}

// Reads a number that must be from low to high.
static int32_t getInt(Reader *r, int bytes, int32_t low, int32_t high)
{
    int32_t value = bytes == 2 ? (int16_t)get(r, 2) : (int32_t)get(r, bytes);
    if (value < low || value > high) {
        r->failed = true;
        return low;
    }
    return value;
}

static float getFloat(Reader *r, float limit)
{
    uint32_t bits = get(r, 4);
    float value;
    memcpy(&value, &bits, 4);
    if (!(fabsf(value) <= limit)) { // also if it is not a number
        r->failed = true;
        return 0;
    }
    return value;
}

static uint32_t checksum(const uint8_t *data, size_t length) // FNV-1a
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

size_t saveEncode(const Table *table, const SaveView *view, const Pack *pack, uint8_t *buffer)
{
    Writer w = {buffer + HEADER};
    memcpy(w.at, pack->hash, sizeof pack->hash);
    w.at += sizeof pack->hash;
    put(&w, view->deck, 4);
    putFloat(&w, view->viewX);
    putFloat(&w, view->viewY);
    put(&w, table->random, 4);
    put(&w, table->random >> 32, 4);
    put(&w, table->cardCount, 2);
    put(&w, table->stackCount, 2);
    put(&w, table->handCount, 2);
    put(&w, table->itemCount, 2);
    for (int i = 0; i < table->cardCount; i++) {
        put(&w, table->cards[i].card, 4);
        put(&w, table->cards[i].below, 2);
        put(&w, table->cards[i].faceUp, 1);
    }
    for (int i = 0; i < table->stackCount; i++) {
        putFloat(&w, table->stacks[i].x);
        putFloat(&w, table->stacks[i].y);
        putFloat(&w, table->stacks[i].rotation);
        put(&w, table->stacks[i].top, 2);
        put(&w, table->stacks[i].count, 2);
    }
    for (int i = 0; i < table->handCount; i++)
        put(&w, table->hand[i], 2);
    for (int i = 0; i < table->itemCount; i++) {
        putFloat(&w, table->items[i].x);
        putFloat(&w, table->items[i].y);
        put(&w, table->items[i].sides, 2);
        put(&w, table->items[i].value, 2);
    }

    size_t length = w.at - buffer;
    w.at = buffer;
    memcpy(w.at, "CGSS", 4);
    w.at += 4;
    put(&w, VERSION, 4);
    put(&w, checksum(buffer + HEADER, length - HEADER), 4);
    return length;
}

// Every card must be in exactly one stack or in the hand.
static bool validPlaces(const Table *table)
{
    bool seen[TABLE_MAX_CARDS] = {false};
    int total = table->handCount;
    for (int i = 0; i < table->handCount; i++) {
        if (seen[table->hand[i]])
            return false;
        seen[table->hand[i]] = true;
    }
    for (int i = 0; i < table->stackCount; i++) {
        int count = 0;
        for (int card = table->stacks[i].top; card >= 0; card = table->cards[card].below) {
            if (seen[card])
                return false;
            seen[card] = true;
            count++;
        }
        if (count != table->stacks[i].count)
            return false;
        total += count;
    }
    return total == table->cardCount;
}

bool saveDecode(Table *table, SaveView *view, const Pack *pack, const uint8_t *data, size_t length)
{
    Reader r = {data + 4, data + length, false};
    if (length < HEADER + sizeof pack->hash || memcmp(data, "CGSS", 4) != 0 || get(&r, 4) != VERSION ||
        get(&r, 4) != checksum(data + HEADER, length - HEADER) ||
        memcmp(r.at, pack->hash, sizeof pack->hash) != 0)
        return false;
    r.at += sizeof pack->hash;

    const float limitX = table->layout.matWidth, limitY = table->layout.matHeight;
    view->deck = get(&r, 4);
    if (!(view->deck & SAVE_PLAYER_DECK) && view->deck >= pack->deckCount) // also PACK_NONE has that bit
        return false;
    view->viewX = getFloat(&r, limitX);
    view->viewY = getFloat(&r, limitY);
    table->random = get(&r, 4);
    table->random |= (uint64_t)get(&r, 4) << 32;
    table->cardCount = getInt(&r, 2, 0, TABLE_MAX_CARDS);
    table->stackCount = getInt(&r, 2, 0, table->cardCount);
    table->handCount = getInt(&r, 2, 0, table->cardCount);
    table->itemCount = getInt(&r, 2, 0, TABLE_MAX_ITEMS);
    int last = table->cardCount - 1;
    for (int i = 0; i < table->cardCount && !r.failed; i++) {
        table->cards[i].card = get(&r, 4);
        table->cards[i].below = getInt(&r, 2, -1, last);
        table->cards[i].faceUp = get(&r, 1) != 0;
        if (table->cards[i].card >= pack->cardCount)
            return false;
    }
    for (int i = 0; i < table->stackCount && !r.failed; i++) {
        table->stacks[i].x = getFloat(&r, limitX);
        table->stacks[i].y = getFloat(&r, limitY);
        table->stacks[i].rotation = getFloat(&r, 360);
        table->stacks[i].top = getInt(&r, 2, 0, last);
        table->stacks[i].count = getInt(&r, 2, 1, table->cardCount);
    }
    for (int i = 0; i < table->handCount && !r.failed; i++) {
        table->hand[i] = getInt(&r, 2, 0, last);
        table->cards[table->hand[i]].faceUp = true;
    }
    for (int i = 0; i < table->itemCount && !r.failed; i++) {
        TableItem *item = &table->items[i];
        item->x = getFloat(&r, limitX);
        item->y = getFloat(&r, limitY);
        item->sides = getInt(&r, 2, 0, TABLE_MAX_SIDES);
        item->value = item->sides ? getInt(&r, 2, 1, item->sides)
                                  : getInt(&r, 2, TABLE_MIN_COUNTER, TABLE_MAX_COUNTER);
    }
    return !r.failed && r.at == r.end && validPlaces(table);
}

// --- Files ---

static bool newPath(char *out, size_t size, const char *path)
{
    int length = snprintf(out, size, "%s.new", path);
    return length > 0 && (size_t)length < size;
}

bool saveWrite(const char *path, const uint8_t *data, size_t length)
{
    char fresh[512];
    if (!newPath(fresh, sizeof fresh, path))
        return false;
    FILE *file = fopen(fresh, "wb");
    if (!file)
        return false;
    bool ok = fwrite(data, 1, length, file) == length;
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        remove(fresh);
        return false;
    }
    remove(path); // the SD card's file system cannot rename over a file
    return rename(fresh, path) == 0;
}

static bool readFrom(const char *path, Table *table, SaveView *view, const Pack *pack, uint8_t *buffer)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    size_t length = fread(buffer, 1, SAVE_MAX_SIZE, file);
    fclose(file);
    return saveDecode(table, view, pack, buffer, length);
}

bool saveRead(const char *path, Table *table, SaveView *view, const Pack *pack, uint8_t *buffer)
{
    char fresh[512];
    TableLayout layout = table->layout;
    if (readFrom(path, table, view, pack, buffer))
        return true;
    tableClear(table, &layout, 0);
    return newPath(fresh, sizeof fresh, path) && readFrom(fresh, table, view, pack, buffer);
}

bool saveExists(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file)
        fclose(file);
    return file != NULL;
}
