// SPDX-License-Identifier: MIT

#include "game.h"

#include "text.h"

#include <jansson.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_LANGUAGES 64

static void copyText(char *out, const char *text)
{
    textCopy(out, GAME_TEXT, text ? text : "", text ? strlen(text) : 0);
}

static float positive(const json_t *value, float fallback)
{
    double number = json_number_value(value);
    return number > 0.01 && number < 1000 ? (float)number : fallback;
}

// Unlike positive(), takes anything but nonsense. Returns 0 if there is no number.
static float number(const json_t *object, const char *name)
{
    double value = json_number_value(json_object_get(object, name));
    return value > -1000 && value < 1000 ? (float)value : 0;
}

static const char *text(const json_t *object, const char *name)
{
    const char *value = json_string_value(json_object_get(object, name));
    return value ? value : "";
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

// The name of the game in the closest language it has.
static const char *coverName(const json_t *meta, const char *language)
{
    const json_t *languages = json_object_get(meta, "languages");
    const char *codes[MAX_LANGUAGES], *fallback = json_string_value(json_object_get(meta, "defaultLocale"));
    int count = 0;
    size_t i;
    json_t *value;
    json_array_foreach(languages, i, value) {
        const char *code = json_string_value(json_object_get(value, "code"));
        if (!code || count == MAX_LANGUAGES)
            break;
        codes[count++] = code;
    }
    int picked = textPickLanguage(codes, count, language, fallback ? fallback : "");
    const char *name = json_string_value(json_object_get(json_array_get(languages, picked < 0 ? count : picked), "name"));
    return name ? name : json_string_value(json_object_get(meta, "name"));
}

const char *gameReadCover(GameCover *cover, const char *path, const char *language)
{
    memset(cover, 0, sizeof *cover);
    Pack pack;
    const char *error = packOpenCover(&pack, path);
    if (error)
        return error;
    json_t *meta = parseMeta(&pack);
    if (meta) {
        copyText(cover->name, coverName(meta, language));
        textCopy(cover->id, sizeof cover->id, text(meta, "id"), strlen(text(meta, "id")));
        const char *url = text(meta, "autoUpdateUrl");
        if (strlen(url) < sizeof cover->url)
            strcpy(cover->url, url);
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
}

static void readExtras(Game *game, const json_t *extras)
{
    size_t i;
    json_t *json;
    json_array_foreach(extras, i, json) {
        const char *property = json_string_value(json_object_get(json, "property"));
        for (uint32_t p = 0; property && p < game->propertyCount && game->extraCount < GAME_MAX_EXTRAS; p++)
            if (strcmp(game->properties[p].name, property) == 0) {
                GameExtra *extra = &game->extras[game->extraCount++];
                const char *group = json_string_value(json_object_get(json, "group"));
                copyText(extra->group, group && *group ? group : "Extras");
                copyText(extra->value, json_string_value(json_object_get(json, "value")));
                extra->property = p;
                extra->source = i;
                break;
            }
    }
}

static CardAction readAction(const json_t *object, const char *name, CardAction fallback)
{
    static const char *const names[] = {"flip", "move", "rotate", "tap", "discard"};
    const char *action = text(object, name);
    for (int i = 0; i < 5; i++)
        if (strcmp(names[i], action) == 0)
            return i;
    return fallback;
}

static float degrees(const json_t *object, const char *name)
{
    double value = json_number_value(json_object_get(object, name));
    return value > -100000 && value < 100000 ? -fmodf(value, 360) : 0;
}

static void readZones(Game *game, const json_t *zones)
{
    size_t i;
    json_t *json;
    json_array_foreach(zones, i, json) {
        const char *type = text(json, "type"), *face = text(json, "face");
        const json_t *position = json_object_get(json, "position"), *size = json_object_get(json, "size");
        GameZone zone = {.kind = strcmp(type, "dice") == 0       ? ZONE_DICE
                                 : strcmp(type, "vertical") == 0 ? ZONE_COLUMN
                                                                 : ZONE_ROW,
                         .x = number(position, "x"),
                         .y = -number(position, "y"),
                         .width = number(size, "x"),
                         .height = number(size, "y"),
                         .rotation = degrees(json, "rotation"),
                         .face = strcmp(face, "down") == 0 ? FACE_DOWN : strcmp(face, "up") == 0 ? FACE_UP : FACE_ANY,
                         .cardRotation = degrees(json, "defaultCardRotation"),
                         .action = readAction(json, "defaultCardAction", game->action),
                         .source = i};
        // CGS shows nothing for areas.
        bool known = zone.kind != ZONE_ROW || strcmp(type, "horizontal") == 0;
        if (known && zone.width > 0 && zone.height > 0 && game->zoneCount < GAME_MAX_ZONES)
            game->zones[game->zoneCount++] = zone;
    }
}

static void readBoards(Game *game, const json_t *cards)
{
    size_t i, j;
    json_t *json, *board;
    json_array_foreach(cards, i, json) {
        json_array_foreach(json_object_get(json, "boards"), j, board) {
            json_int_t image = json_integer_value(json_object_get(board, "image"));
            const json_t *corner = json_object_get(board, "offsetMin"), *size = json_object_get(board, "size");
            GameBoard found = {.image = image, .width = number(size, "x"), .height = number(size, "y")};
            if (image < 0 || image >= game->pack.imageCount || found.width <= 0 || found.height <= 0 ||
                game->boardCount == GAME_MAX_BOARDS)
                continue;
            // The corner is relative to the bottom left one of the mat.
            found.x = number(corner, "x") + (found.width - game->matWidth) / 2;
            found.y = (game->matHeight - found.height) / 2 - number(corner, "y");
            copyText(found.card, text(json, "card"));
            game->boards[game->boardCount++] = found;
        }
    }
}

static void readTable(Game *game, const json_t *meta)
{
    const json_t *mat = json_object_get(meta, "playMatSize"), *grid = json_object_get(meta, "playMatGridCellSize");
    game->matWidth = positive(json_object_get(mat, "x"), 36);
    game->matHeight = positive(json_object_get(mat, "y"), 36);
    game->gridX = json_object_get(grid, "x") ? fmaxf(0, number(grid, "x")) : 0.5f;
    game->gridY = json_object_get(grid, "y") ? fmaxf(0, number(grid, "y")) : 0.5f;
    if (game->gridX < 0.05f || game->gridY < 0.05f)
        game->gridX = game->gridY = 0; // both are needed to snap
    game->playMat = metaImage(&game->pack, meta, "playMat");
    game->rotation = positive(json_object_get(meta, "gameCardRotationDegrees"), 90);
    game->action = readAction(meta, "gameDefaultCardAction", ACTION_FLIP);
    game->cardRotation = degrees(meta, "cardRotationDefault");
    game->cardRotationProperty = -1;
    for (uint32_t i = 0; i < game->propertyCount; i++)
        if (strcmp(game->properties[i].name, text(meta, "cardRotationIdentifier")) == 0)
            game->cardRotationProperty = i;
    const char *url = text(meta, "rulesUrl");
    textCopy(game->rulesUrl, sizeof game->rulesUrl, url, strlen(url));
    json_int_t hand = json_integer_value(json_object_get(meta, "gameStartHandCount"));
    game->startHand = hand > 0 && hand < 1000 ? hand : 0;
    json_int_t points = json_integer_value(json_object_get(meta, "gameStartPointsCount"));
    game->startPoints = points > 0 && points < 10000 ? points : 0;

    const char *sharing = text(meta, "deckSharePreference");
    game->sharing = strcmp(sharing, "ask") == 0 ? DECK_ASKED : strcmp(sharing, "individual") == 0 ? DECK_INDIVIDUAL
                                                                                                    : DECK_SHARED;

    size_t i;
    json_t *json;
    json_array_foreach(json_object_get(meta, "gamePlayPlayerRotations"), i, json) {
        double value = json_number_value(json);
        if (game->seatCount < GAME_MAX_SEATS)
            game->seatRotations[game->seatCount++] = value > -100000 && value < 100000 ? -fmodf(value, 360) : 0;
    }
    json_array_foreach(json_object_get(meta, "gamePlayDeckPositions"), i, json) {
        if (game->positionCount == GAME_MAX_POSITIONS)
            break;
        game->positions[game->positionCount].x = number(json, "x");
        game->positions[game->positionCount++].y = -number(json, "y");
    }
    json_array_foreach(json_object_get(meta, "deckPlayCards"), i, json) {
        const char *decks = text(json, "deckQuery"), *query = text(json, "cardQuery");
        int32_t deck = 0;
        if ((*decks && (strncmp(decks, "playerSeat=", 11) != 0 || !textInteger(decks + 11, strlen(decks + 11), &deck))) ||
            game->playCardCount == GAME_MAX_PLAY_CARDS)
            continue;
        GamePlayCard *card = &game->playCards[game->playCardCount++];
        const json_t *position = json_object_get(json, "position");
        textCopy(card->query, sizeof card->query, query, strlen(query));
        card->deck = deck;
        card->x = number(position, "x");
        card->y = -number(position, "y");
        card->rotation = degrees(json, "rotation");
    }
    readZones(game, json_object_get(meta, "gamePlayZones"));
    readBoards(game, json_object_get(meta, "gameBoardCards"));
}

static PropertyType propertyType(const json_t *property)
{
    if (json_is_array(json_object_get(property, "values")))
        return PROPERTY_ENUM;
    const char *type = json_string_value(json_object_get(property, "type"));
    if (type && strcmp(type, "integer") == 0)
        return PROPERTY_INTEGER;
    if (type && strcmp(type, "boolean") == 0)
        return PROPERTY_BOOLEAN;
    if (type && (strcmp(type, "object") == 0 || strcmp(type, "objectList") == 0))
        return PROPERTY_OBJECT;
    return PROPERTY_TEXT;
}

static bool readProperty(GameProperty *property, const json_t *json)
{
    copyText(property->name, json_string_value(json_object_get(json, "name")));
    copyText(property->displayEmpty, json_string_value(json_object_get(json, "displayEmpty")));
    property->type = propertyType(json);
    if (property->type != PROPERTY_ENUM)
        return true;

    const json_t *values = json_object_get(json, "values");
    size_t count = json_array_size(values), i;
    property->choices = calloc(count + 1, sizeof *property->choices);
    if (!property->choices)
        return false;
    bool hasEmpty = property->displayEmpty[0], emptyFirst = json_is_true(json_object_get(json, "displayEmptyFirst"));
    GameChoice empty = {.empty = true, .flag = 1u << (count & 31)}; // the next free bit, as in CGS
    strcpy(empty.key, property->displayEmpty);
    if (hasEmpty && emptyFirst)
        property->choices[property->choiceCount++] = empty;
    json_t *value;
    json_array_foreach(values, i, value) {
        GameChoice *choice = &property->choices[property->choiceCount++];
        copyText(choice->key, json_string_value(json_object_get(value, "key")));
        choice->flag = (uint32_t)json_integer_value(json_object_get(value, "flag"));
    }
    if (hasEmpty && !emptyFirst)
        property->choices[property->choiceCount++] = empty;
    property->emptyFlag = empty.flag;
    return true;
}

// Takes the names of the game, its properties and choices from the pack's current language. They are the
// first strings of a language, in this order.
static void readLabels(Game *game, const json_t *meta)
{
    const Pack *pack = &game->pack;
    const json_t *properties = json_object_get(meta, "cardProperties");
    uint32_t next = 0;
#define LABEL(original) (next < pack->labelCount ? packTranslate(pack, next, original) : (original)); next++
    const char *text = LABEL(json_string_value(json_object_get(meta, "name")));
    copyText(game->name, text);
    for (uint32_t i = 0; i < game->propertyCount; i++) {
        GameProperty *property = &game->properties[i];
        const json_t *json = json_array_get(properties, i);
        text = LABEL(json_string_value(json_object_get(json, "display")));
        copyText(property->display, text);
        const char *emptyText = LABEL(property->displayEmpty);
        const json_t *values = json_object_get(json, "values");
        size_t value = 0;
        for (uint32_t c = 0; c < property->choiceCount; c++) {
            if (property->choices[c].empty) {
                copyText(property->choices[c].display, emptyText);
                continue;
            }
            text = LABEL(json_string_value(json_object_get(json_array_get(values, value++), "display")));
            copyText(property->choices[c].display, text);
        }
    }

    // Labels that older packs lack. The groups of extras follow the zones.
    text = LABEL(json_string_value(json_object_get(meta, "gamePlayDeckName")));
    copyText(game->deckName, text);
    const json_t *zones = json_object_get(meta, "gamePlayZones");
    uint32_t firstZone = next, firstExtra = next + json_array_size(zones);
    for (int i = 0; i < game->zoneCount; i++) {
        next = firstZone + game->zones[i].source;
        text = LABEL(json_string_value(json_object_get(json_array_get(zones, game->zones[i].source), "name")));
        copyText(game->zones[i].title, text);
    }
    for (int i = 0; i < game->extraCount; i++) {
        next = firstExtra + game->extras[i].source;
        text = LABEL(game->extras[i].group);
        copyText(game->extras[i].title, text);
    }
#undef LABEL
}

static void setLanguage(Game *game, const char *language, const json_t *meta)
{
    const Pack *pack = &game->pack;
    const char *codes[MAX_LANGUAGES], *fallback = json_string_value(json_object_get(meta, "defaultLocale"));
    int count = 0;
    for (; count < MAX_LANGUAGES && count < (int)pack->languageCount; count++)
        codes[count] = packString(pack, pack->languages[count].code);
    // If this fails, the game can still be used without translations.
    packSetLanguage(&game->pack, textPickLanguage(codes, count, language, fallback ? fallback : ""));
    readLabels(game, meta);
}

void gameSetLanguage(Game *game, const char *language)
{
    json_t *meta = parseMeta(&game->pack);
    if (meta)
        setLanguage(game, language, meta);
    json_decref(meta);
}

const char *gameOpen(Game *game, const char *path, const char *language)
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

    readCardSize(meta, &game->cardWidth, &game->cardHeight);
    game->cardBack = metaImage(&game->pack, meta, "cardBack");

    json_t *properties = json_object_get(meta, "cardProperties");
    game->propertyCount = game->pack.propertyCount < GAME_MAX_PROPERTIES ? game->pack.propertyCount
                                                                         : GAME_MAX_PROPERTIES;
    for (uint32_t i = 0; i < game->propertyCount; i++)
        if (!readProperty(&game->properties[i], json_array_get(properties, i))) {
            json_decref(meta);
            gameClose(game);
            return "Not enough memory";
        }
    textCopy(game->id, GAME_ID, text(meta, "id"), strlen(text(meta, "id")));
    copyText(game->originalName, json_string_value(json_object_get(meta, "name")));
    const char *deckId = json_string_value(json_object_get(meta, "deckFileTxtId"));
    game->deckIdIsSet = !deckId || strcmp(deckId, "id") != 0;
    readExtras(game, json_object_get(meta, "extras"));
    game->cardNameIsUnique = !json_is_false(json_object_get(meta, "cardNameIsUnique"));

    readTable(game, meta);
    findStartDecks(game, json_object_get(meta, "gameStartDecks"));
    setLanguage(game, language, meta);
    json_decref(meta);
    return NULL;
}

void gameClose(Game *game)
{
    for (uint32_t i = 0; i < game->propertyCount; i++)
        free(game->properties[i].choices);
    game->propertyCount = 0;
    packClose(&game->pack);
}
