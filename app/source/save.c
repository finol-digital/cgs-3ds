// SPDX-License-Identifier: MIT
//
// File layout, little-endian: "CGSS", version, checksum of the rest, the pack's hash, then the
// fields in the order of saveEncode().

#include "save.h"

#include <math.h>
#include <string.h>

#define VERSION 3 // 1 and 2 are still read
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

static void putCount(Writer *w, int count)
{
    put(w, count, 2);
}

// The names that stacks use, each as its length and bytes.
static void putNames(Writer *w, const Table *table)
{
    putCount(w, TABLE_NAMES);
    for (int i = 0; i < TABLE_NAMES; i++) {
        size_t length = strlen(table->names[i]);
        put(w, length, 1);
        memcpy(w->at, table->names[i], length);
        w->at += length;
    }
}

size_t saveEncode(const Table *table, const SaveView *view, const Pack *pack, uint8_t *buffer)
{
    Writer w = {buffer + HEADER};
    memcpy(w.at, pack->hash, sizeof pack->hash);
    w.at += sizeof pack->hash;
    putFloat(&w, view->viewX);
    putFloat(&w, view->viewY);
    putFloat(&w, view->zoom);
    putFloat(&w, view->angle);
    put(&w, table->random, 4);
    put(&w, table->random >> 32, 4);
    put(&w, table->points, 4);
    put(&w, table->boards, 4);
    putCount(&w, table->decksLoaded);
    putCount(&w, table->cardCount);
    putCount(&w, table->stackCount);
    putCount(&w, table->itemCount);
    putCount(&w, table->handCount);
    putCount(&w, table->currentHand);
    putCount(&w, tableFind(table, table->deck)); // ids are only for as long as the app runs
    // The face is saved for each card, from when those of a stack could differ.
    bool faceUp[TABLE_MAX_CARDS];
    for (int i = 0; i < table->cardCount; i++)
        faceUp[i] = table->cards[i].faceUp;
    for (int i = 0; i < table->stackCount; i++)
        for (int card = table->stacks[i].top; card >= 0; card = table->cards[card].below)
            faceUp[card] = table->stacks[i].faceUp;
    for (int i = 0; i < table->cardCount; i++) {
        put(&w, table->cards[i].card, 4);
        put(&w, table->cards[i].below, 2);
        put(&w, faceUp[i], 1);
    }
    for (int i = 0; i < table->stackCount; i++) {
        putFloat(&w, table->stacks[i].x);
        putFloat(&w, table->stacks[i].y);
        putFloat(&w, table->stacks[i].rotation);
        put(&w, table->stacks[i].top, 2);
        put(&w, table->stacks[i].count, 2);
        put(&w, table->stacks[i].zone, 1);
        put(&w, table->stacks[i].name, 1);
    }
    for (int h = 0; h < table->handCount; h++) {
        putCount(&w, table->hands[h].count);
        for (int i = 0; i < table->hands[h].count; i++)
            put(&w, table->hands[h].cards[i], 2);
    }
    for (int i = 0; i < table->itemCount; i++) {
        putFloat(&w, table->items[i].x);
        putFloat(&w, table->items[i].y);
        putFloat(&w, table->items[i].rotation);
        put(&w, table->items[i].sides, 2);
        put(&w, table->items[i].value, 2);
        put(&w, table->items[i].color, 1);
    }
    putNames(&w, table);

    size_t length = w.at - buffer;
    w.at = buffer;
    memcpy(w.at, "CGSS", 4);
    w.at += 4;
    put(&w, VERSION, 4);
    put(&w, checksum(buffer + HEADER, length - HEADER), 4);
    return length;
}

// Every card must be in exactly one stack or hand.
static bool validPlaces(const Table *table)
{
    bool seen[TABLE_MAX_CARDS] = {false};
    int total = 0;
    for (int h = 0; h < table->handCount; h++) {
        const TableHand *hand = &table->hands[h];
        for (int i = 0; i < hand->count; i++) {
            if (seen[hand->cards[i]])
                return false;
            seen[hand->cards[i]] = true;
        }
        total += hand->count;
    }
    for (int i = 0; i < table->stackCount; i++) {
        int count = 0;
        for (int card = table->stacks[i].top; card >= 0; card = table->cards[card].below) {
            if (seen[card])
                return false;
            seen[card] = true;
            count++;
        }
        if (count != table->stacks[i].count || (count > 1 && table->stacks[i].zone >= 0))
            return false;
        total += count;
    }
    return total == table->cardCount;
}

static void getHand(Reader *r, Table *table, TableHand *hand, int count)
{
    if (count > TABLE_MAX_CARDS - hand->count)
        r->failed = true;
    for (int i = 0; i < count && !r->failed; i++) {
        int card = getInt(r, 2, 0, table->cardCount - 1);
        hand->cards[hand->count++] = card;
    }
}

static void getNames(Reader *r, Table *table)
{
    int count = getInt(r, 2, 0, TABLE_NAMES);
    for (int i = 0; i < count && !r->failed; i++) {
        int length = getInt(r, 1, 0, TABLE_NAME - 1);
        if (r->end - r->at < length)
            r->failed = true;
        else
            memcpy(table->names[i], r->at, length);
        r->at += r->failed ? 0 : length;
    }
}

bool saveDecode(Table *table, SaveView *view, const Pack *pack, const uint8_t *data, size_t length)
{
    Reader r = {data + 4, data + length, false};
    if (length < HEADER + sizeof pack->hash || memcmp(data, "CGSS", 4) != 0)
        return false;
    int version = getInt(&r, 4, 1, VERSION);
    if (r.failed || get(&r, 4) != checksum(data + HEADER, length - HEADER) ||
        memcmp(r.at, pack->hash, sizeof pack->hash) != 0)
        return false;
    r.at += sizeof pack->hash;

    const float limitX = table->layout.matWidth, limitY = table->layout.matHeight;
    *view = (SaveView){0};
    if (version == 1)
        get(&r, 4); // the deck to deal again, which is now asked for
    view->viewX = getFloat(&r, limitX);
    view->viewY = getFloat(&r, limitY);
    if (version > 1) {
        view->zoom = getFloat(&r, 100);
        view->angle = getFloat(&r, 360);
    }
    table->random = get(&r, 4);
    table->random |= (uint64_t)get(&r, 4) << 32;
    int deck = 0, hands = 1, firstHand = 0;
    if (version > 1) {
        table->points = getInt(&r, 4, -TABLE_MAX_POINTS, TABLE_MAX_POINTS);
        table->boards = get(&r, 4);
        table->decksLoaded = getInt(&r, 2, 0, INT16_MAX);
    }
    table->cardCount = getInt(&r, 2, 0, TABLE_MAX_CARDS);
    table->stackCount = getInt(&r, 2, 0, table->cardCount);
    if (version == 1)
        firstHand = getInt(&r, 2, 0, table->cardCount);
    table->itemCount = getInt(&r, 2, 0, TABLE_MAX_ITEMS);
    if (version > 1) {
        hands = getInt(&r, 2, 1, SAVE_HANDS);
        table->handCount = hands < TABLE_MAX_HANDS ? hands : TABLE_MAX_HANDS;
        table->currentHand = getInt(&r, 2, 0, hands - 1);
        if (table->currentHand >= table->handCount)
            table->currentHand = table->handCount - 1;
        deck = getInt(&r, 2, -1, table->stackCount - 1);
    }
    int last = table->cardCount - 1;
    for (int i = 0; i < table->cardCount && !r.failed; i++) {
        table->cards[i].card = get(&r, 4);
        table->cards[i].below = getInt(&r, 2, -1, last);
        table->cards[i].faceUp = get(&r, 1) != 0;
        if (table->cards[i].card >= pack->cardCount)
            return false;
    }
    for (int i = 0; i < table->stackCount && !r.failed; i++) {
        TableStack *stack = &table->stacks[i];
        stack->x = getFloat(&r, limitX);
        stack->y = getFloat(&r, limitY);
        stack->rotation = getFloat(&r, 360);
        stack->top = getInt(&r, 2, 0, last);
        stack->count = getInt(&r, 2, 1, table->cardCount);
        stack->faceUp = !r.failed && table->cards[stack->top].faceUp;
        stack->zone = version > 1 ? (int8_t)get(&r, 1) : -1;
        stack->name = version > 1 ? (int8_t)get(&r, 1) : -1;
        stack->id = ++table->nextId;
        if (stack->zone < -1 || stack->zone >= table->layout.zoneCount || stack->name < -1 || stack->name >= TABLE_NAMES)
            return false;
    }
    table->deck = deck >= 0 && deck < table->stackCount ? table->stacks[deck].id : 0;
    // The last hand gets the cards of those that there is no more room for.
    for (int h = 0; h < hands && !r.failed; h++)
        getHand(&r, table, &table->hands[h < table->handCount ? h : table->handCount - 1],
                version > 1 ? getInt(&r, 2, 0, table->cardCount) : firstHand);
    for (int i = 0; i < table->itemCount && !r.failed; i++) {
        TableItem *item = &table->items[i];
        item->id = ++table->nextId;
        item->x = getFloat(&r, limitX);
        item->y = getFloat(&r, limitY);
        item->rotation = version > 2 ? getFloat(&r, 360) : 0;
        item->sides = getInt(&r, 2, 0, TABLE_MAX_SIDES);
        item->value = item->sides ? getInt(&r, 2, 1, item->sides)
                                  : getInt(&r, 2, TABLE_MIN_COUNTER, TABLE_MAX_COUNTER);
        // Counters used to be blue.
        item->color = version > 1 ? getInt(&r, 1, 0, TABLE_COLORS - 1) : item->sides ? 0 : TABLE_BLUE;
    }
    if (version > 1)
        getNames(&r, table);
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

void saveDelete(const char *path)
{
    char fresh[512];
    remove(path);
    if (newPath(fresh, sizeof fresh, path))
        remove(fresh);
}
