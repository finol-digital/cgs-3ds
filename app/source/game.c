// SPDX-License-Identifier: MIT

#include "game.h"

#include <jansson.h>
#include <string.h>

// Copies as much as fits without splitting a UTF-8 character.
static void copyText(char *out, const char *text)
{
    size_t length = text ? strlen(text) : 0;
    if (length >= GAME_TEXT) {
        length = GAME_TEXT - 1;
        while (length > 0 && (text[length] & 0xC0) == 0x80)
            length--;
    }
    if (length)
        memcpy(out, text, length);
    out[length] = '\0';
}

static float positive(const json_t *value, float fallback)
{
    double number = json_number_value(value);
    return number > 0.01 && number < 1000 ? (float)number : fallback;
}

// The pack's metadata, or NULL if it is damaged.
static json_t *parseMeta(const Pack *pack)
{
    // The section is padded with NULs.
    json_t *meta = json_loadb(pack->meta, strnlen(pack->meta, pack->metaLength), 0, NULL);
    if (json_is_object(meta))
        return meta;
    json_decref(meta);
    return NULL;
}

static uint32_t metaImage(const Pack *pack, const json_t *meta, const char *name)
{
    const json_t *image = json_object_get(json_object_get(meta, "images"), name);
    json_int_t index = json_integer_value(image);
    return json_is_integer(image) && index >= 0 && index < pack->imageCount ? (uint32_t)index : PACK_NONE;
}

static void readCardSize(const json_t *meta, float *width, float *height)
{
    const json_t *size = json_object_get(meta, "cardSize");
    *width = positive(json_object_get(size, "x"), 2.5f);
    *height = positive(json_object_get(size, "y"), 3.5f);
}

const char *gameReadCover(GameCover *cover, const char *path)
{
    memset(cover, 0, sizeof *cover);
    Pack pack;
    const char *error = packOpenCover(&pack, path);
    if (error)
        return error;
    json_t *meta = parseMeta(&pack);
    if (meta) {
        copyText(cover->name, json_string_value(json_object_get(meta, "name")));
        readCardSize(meta, &cover->cardWidth, &cover->cardHeight);
        uint32_t back = metaImage(&pack, meta, "cardBack"), banner = metaImage(&pack, meta, "banner");
        cover->hasCardBack = back != PACK_NONE;
        if (cover->hasCardBack)
            cover->cardBack = pack.images[back];
        cover->hasBanner = banner != PACK_NONE;
        if (cover->hasBanner)
            cover->banner = pack.images[banner];
        cover->thumbs = pack.thumbs;
        cover->zooms = pack.zooms;
        json_decref(meta);
    } else {
        error = "The pack is damaged (metadata)";
    }
    packClose(&pack);
    return error;
}

static void findStartDecks(Game *game, const json_t *names)
{
    const Pack *pack = &game->pack;
    size_t i;
    json_t *value;
    json_array_foreach(names, i, value) {
        const char *name = json_string_value(value);
        for (uint32_t deck = 0; name && deck < pack->deckCount; deck++)
            if (game->startDeckCount < GAME_MAX_START_DECKS &&
                strcmp(packString(pack, pack->decks[deck].name), name) == 0) {
                game->startDecks[game->startDeckCount++] = deck;
                break;
            }
    }
    if (game->startDeckCount == 0 && pack->deckCount > 0)
        game->startDeckCount = 1; // the first deck
}

const char *gameOpen(Game *game, const char *path)
{
    memset(game, 0, sizeof *game);
    const char *error = packOpen(&game->pack, path);
    if (error)
        return error;

    json_t *meta = parseMeta(&game->pack);
    if (!meta) {
        gameClose(game);
        return "The pack is damaged (metadata)";
    }

    copyText(game->name, json_string_value(json_object_get(meta, "name")));
    readCardSize(meta, &game->cardWidth, &game->cardHeight);
    game->cardBack = metaImage(&game->pack, meta, "cardBack");

    json_t *properties = json_object_get(meta, "cardProperties");
    game->propertyCount = game->pack.propertyCount < GAME_MAX_PROPERTIES ? game->pack.propertyCount
                                                                         : GAME_MAX_PROPERTIES;
    for (uint32_t i = 0; i < game->propertyCount; i++)
        copyText(game->properties[i],
                 json_string_value(json_object_get(json_array_get(properties, i), "display")));

    json_t *mat = json_object_get(meta, "playMatSize"), *grid = json_object_get(meta, "playMatGridCellSize");
    game->matWidth = positive(json_object_get(mat, "x"), 36);
    game->matHeight = positive(json_object_get(mat, "y"), 36);
    game->gridX = positive(json_object_get(grid, "x"), 0.5f);
    game->gridY = positive(json_object_get(grid, "y"), 0.5f);
    game->rotation = positive(json_object_get(meta, "gameCardRotationDegrees"), 90);
    const char *action = json_string_value(json_object_get(meta, "gameDefaultCardAction"));
    game->rotateByDefault = action && strcmp(action, "rotate") == 0;
    json_int_t hand = json_integer_value(json_object_get(meta, "gameStartHandCount"));
    game->startHand = hand > 0 && hand < 1000 ? hand : 0;
    json_int_t points = json_integer_value(json_object_get(meta, "gameStartPointsCount"));
    game->startPoints = points > 0 && points < 10000 ? points : 0;
    findStartDecks(game, json_object_get(meta, "gameStartDecks"));
    json_decref(meta);
    return NULL;
}

void gameClose(Game *game)
{
    packClose(&game->pack);
}
