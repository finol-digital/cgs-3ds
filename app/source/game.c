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

    // The section is padded with NULs.
    size_t length = strnlen(game->pack.meta, game->pack.metaLength);
    json_t *meta = json_loadb(game->pack.meta, length, 0, NULL);
    if (!json_is_object(meta)) {
        json_decref(meta);
        gameClose(game);
        return "The pack is damaged (metadata)";
    }

    copyText(game->name, json_string_value(json_object_get(meta, "name")));
    json_t *size = json_object_get(meta, "cardSize");
    game->cardWidth = positive(json_object_get(size, "x"), 2.5f);
    game->cardHeight = positive(json_object_get(size, "y"), 3.5f);

    game->cardBack = PACK_NONE;
    json_t *back = json_object_get(json_object_get(meta, "images"), "cardBack");
    if (json_is_integer(back) && json_integer_value(back) >= 0 &&
        json_integer_value(back) < game->pack.imageCount)
        game->cardBack = json_integer_value(back);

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
