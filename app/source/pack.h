// SPDX-License-Identifier: MIT
//
// Reads .cgspack files (docs/PACK_FORMAT.md). Everything but the images is kept in memory.
// Standard C only, so it can also be tested on a PC.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define PACK_NONE UINT32_MAX
#define PACK_MAX_INDEX_SIZE (16u << 20) // memory budget for everything but images

typedef struct {
    uint32_t code, name; // strings
} PackSet;

typedef struct {
    uint32_t id; // string
    uint32_t image;
} PackBack;

typedef struct {
    uint32_t id, name; // strings
    uint32_t set, back, image, row, order;
} PackCard;

typedef struct {
    uint32_t name;         // string
    uint32_t first, count; // deckCards
} PackDeck;

typedef struct {
    uint32_t card, count;
} PackDeckCard;

typedef struct {
    uint32_t thumbOffset, thumbLength, zoomOffset, zoomLength;
} PackImage;

typedef struct {
    uint32_t offset, length, count;
} PackSection;

typedef struct {
    FILE *file;
    uint8_t hash[32]; // identifies the content
    const char *meta; // JSON, not NUL-terminated
    uint32_t metaLength;
    const char *strings;
    const PackSet *sets;
    const PackBack *backs;
    const PackCard *cards;
    const uint32_t *properties;    // propertyCount strings per row, the text to show
    const uint32_t *rawProperties; // the same, as in the game's data; NULL in older packs
    const PackDeck *decks;
    const PackDeckCard *deckCards;
    const PackImage *images;
    uint32_t stringsLength, setCount, backCount, cardCount, rowCount, propertyCount, imageCount;
    uint32_t deckCount, deckCardCount;
    PackSection thumbs, zooms;
} Pack;

// Returns NULL, or a message saying why the pack cannot be used. Checks every index and string
// offset once, so users of the pack need not.
const char *packOpen(Pack *pack, const char *path);
// Like packOpen, but reads only the metadata and the list of images, which is quick for any pack.
// All other records are missing.
const char *packOpenCover(Pack *pack, const char *path);
void packClose(Pack *pack);

static inline const char *packString(const Pack *pack, uint32_t offset)
{
    return pack->strings + offset;
}

static inline const char *packProperty(const Pack *pack, const PackCard *card, uint32_t property)
{
    return packString(pack, pack->properties[card->row * pack->propertyCount + property]);
}

// The property as in the game's data, which filters use. Older packs only have the text to show.
static inline const char *packRawProperty(const Pack *pack, const PackCard *card, uint32_t property)
{
    const uint32_t *values = pack->rawProperties ? pack->rawProperties : pack->properties;
    return packString(pack, values[card->row * pack->propertyCount + property]);
}

// Reads an image's .t3x file. Returns its length, or 0 on error or if it exceeds the capacity.
size_t packReadImage(Pack *pack, uint32_t image, bool zoom, void *buffer, size_t capacity);
