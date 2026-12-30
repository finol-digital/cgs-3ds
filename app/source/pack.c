// SPDX-License-Identifier: MIT

#include "pack.h"

#include <stdlib.h>
#include <string.h>

#define VERSION 1
#define MAX_SECTIONS 64

typedef struct {
    char magic[4];
    uint16_t version, sectionCount;
    uint32_t fileSize, reserved;
    uint8_t hash[32];
} Header;

typedef struct {
    char tag[4];
    PackSection section;
} TableEntry;

_Static_assert(sizeof(Header) == 48 && sizeof(TableEntry) == 16, "unexpected padding");

static bool readAt(FILE *file, uint32_t offset, void *buffer, size_t length)
{
    return fseek(file, (long)offset, SEEK_SET) == 0 && fread(buffer, 1, length, file) == length;
}

static const char *loadSection(Pack *pack, const PackSection *section, uint32_t recordSize,
                               uint32_t *budget, const void **data)
{
    if (recordSize != 0 && (uint64_t)section->count * recordSize != section->length)
        return "The pack is damaged (section size)";
    if (section->length > *budget)
        return "The game is too large for this console";
    *budget -= section->length;
    void *memory = malloc(section->length ? section->length : 1);
    if (!memory)
        return "Not enough memory";
    *data = memory;
    if (!readAt(pack->file, section->offset, memory, section->length))
        return "The pack could not be read";
    return NULL;
}

static bool validString(const Pack *pack, uint32_t offset)
{
    return offset < pack->stringsLength;
}

static bool validImage(const Pack *pack, uint32_t image)
{
    return image == PACK_NONE || image < pack->imageCount;
}

static bool inside(const PackSection *section, uint32_t offset, uint32_t length)
{
    return offset <= section->length && length <= section->length - offset;
}

static bool validImages(const Pack *pack)
{
    for (uint32_t i = 0; i < pack->imageCount; i++) {
        const PackImage *image = &pack->images[i];
        if (!inside(&pack->thumbs, image->thumbOffset, image->thumbLength) ||
            !inside(&pack->zooms, image->zoomOffset, image->zoomLength))
            return false;
    }
    return true;
}

static bool validRecords(const Pack *pack)
{
    // The last string's end also ends the section, so any offset inside it is a proper string.
    if (pack->stringsLength == 0 || pack->strings[pack->stringsLength - 1] != '\0')
        return false;
    for (uint32_t i = 0; i < pack->setCount; i++)
        if (!validString(pack, pack->sets[i].code) || !validString(pack, pack->sets[i].name))
            return false;
    for (uint32_t i = 0; i < pack->backCount; i++)
        if (!validString(pack, pack->backs[i].id) || !validImage(pack, pack->backs[i].image))
            return false;
    for (uint32_t i = 0; i < pack->cardCount; i++) {
        const PackCard *card = &pack->cards[i];
        if (!validString(pack, card->id) || !validString(pack, card->name) || card->set >= pack->setCount ||
            (card->back != PACK_NONE && card->back >= pack->backCount) || !validImage(pack, card->image) ||
            card->row >= pack->rowCount)
            return false;
    }
    for (uint32_t i = 0; i < pack->rowCount * pack->propertyCount; i++)
        if (!validString(pack, pack->properties[i]) ||
            (pack->rawProperties && !validString(pack, pack->rawProperties[i])))
            return false;
    for (uint32_t i = 0; i < pack->deckCount; i++) {
        const PackDeck *deck = &pack->decks[i];
        if (!validString(pack, deck->name) || deck->first > pack->deckCardCount ||
            deck->count > pack->deckCardCount - deck->first)
            return false;
    }
    for (uint32_t i = 0; i < pack->deckCardCount; i++)
        if (pack->deckCards[i].card >= pack->cardCount)
            return false;
    for (uint32_t i = 0; i < pack->languageCount; i++)
        if (!validString(pack, pack->languages[i].code))
            return false;
    return validImages(pack);
}

static const char *load(Pack *pack, bool coverOnly)
{
    Header header;
    if (!readAt(pack->file, 0, &header, sizeof header) || memcmp(header.magic, "CGSP", 4) != 0)
        return "This is not a game pack";
    if (header.version != VERSION)
        return "The pack was made for another version of this app";
    if (fseek(pack->file, 0, SEEK_END) != 0 || ftell(pack->file) != (long)header.fileSize)
        return "The pack is incomplete";
    if (header.sectionCount > MAX_SECTIONS)
        return "The pack is damaged (section count)";

    TableEntry table[MAX_SECTIONS];
    if (!readAt(pack->file, sizeof header, table, header.sectionCount * sizeof *table))
        return "The pack could not be read";

    enum { META, STRS, SETS, BACK, CARD, PROP, DECK, DCRD, IMGS, THMB, ZOOM, PRAW, LANG, LIDX, LSTR, COUNT };
    static const char tags[COUNT][5] = {"META", "STRS", "SETS", "BACK", "CARD", "PROP",
                                         "DECK", "DCRD", "IMGS", "THMB", "ZOOM", "PRAW", "LANG", "LIDX", "LSTR"};
    PackSection sections[COUNT];
    for (int t = 0; t < COUNT; t++) {
        bool found = false;
        for (int i = 0; i < header.sectionCount && !found; i++) {
            if (memcmp(table[i].tag, tags[t], 4) != 0)
                continue;
            sections[t] = table[i].section;
            found = true;
        }
        if (!found && t >= PRAW) { // these came later
            sections[t] = (PackSection){0};
            continue;
        }
        if (!found || sections[t].offset > header.fileSize ||
            sections[t].length > header.fileSize - sections[t].offset)
            return "The pack is damaged (section table)";
    }

    memcpy(pack->hash, header.hash, sizeof pack->hash);
    pack->thumbs = sections[THMB];
    pack->zooms = sections[ZOOM];
    pack->metaLength = sections[META].length;
    pack->imageCount = sections[IMGS].count;

    uint32_t budget = PACK_MAX_INDEX_SIZE;
    const char *error;
    if ((error = loadSection(pack, &sections[META], 0, &budget, (const void **)&pack->meta)) ||
        (error = loadSection(pack, &sections[IMGS], sizeof(PackImage), &budget, (const void **)&pack->images)))
        return error;
    if (coverOnly)
        return validImages(pack) ? NULL : "The pack is damaged (records)";

    pack->stringsLength = sections[STRS].length;
    pack->setCount = sections[SETS].count;
    pack->backCount = sections[BACK].count;
    pack->cardCount = sections[CARD].count;
    pack->rowCount = sections[PROP].count;
    pack->deckCount = sections[DECK].count;
    pack->deckCardCount = sections[DCRD].count;
    pack->languageCount = sections[LANG].count;
    pack->languageIndexes = sections[LIDX];
    pack->languageTexts = sections[LSTR];
    uint32_t rowSize = pack->rowCount ? sections[PROP].length / pack->rowCount : 0;
    if (rowSize % 4 != 0 || (uint64_t)rowSize * pack->rowCount != sections[PROP].length)
        return "The pack is damaged (properties)";
    pack->propertyCount = rowSize / 4;
    bool hasRaw = sections[PRAW].offset != 0;
    if (hasRaw && (sections[PRAW].count != pack->rowCount || sections[PRAW].length != sections[PROP].length))
        return "The pack is damaged (properties)";

    if ((error = loadSection(pack, &sections[STRS], 0, &budget, (const void **)&pack->strings)) ||
        (error = loadSection(pack, &sections[SETS], sizeof(PackSet), &budget, (const void **)&pack->sets)) ||
        (error = loadSection(pack, &sections[BACK], sizeof(PackBack), &budget, (const void **)&pack->backs)) ||
        (error = loadSection(pack, &sections[CARD], sizeof(PackCard), &budget, (const void **)&pack->cards)) ||
        (error = loadSection(pack, &sections[PROP], 0, &budget, (const void **)&pack->properties)) ||
        (hasRaw &&
         (error = loadSection(pack, &sections[PRAW], 0, &budget, (const void **)&pack->rawProperties))) ||
        (error = loadSection(pack, &sections[DECK], sizeof(PackDeck), &budget, (const void **)&pack->decks)) ||
        (error = loadSection(pack, &sections[DCRD], sizeof(PackDeckCard), &budget, (const void **)&pack->deckCards)) ||
        (error = loadSection(pack, &sections[LANG], sizeof(PackLanguage), &budget, (const void **)&pack->languages)))
        return error;
    return validRecords(pack) ? NULL : "The pack is damaged (records)";
}

static const char *openPack(Pack *pack, const char *path, bool coverOnly)
{
    memset(pack, 0, sizeof *pack);
    pack->file = fopen(path, "rb");
    if (!pack->file)
        return "The pack could not be opened";
    const char *error = load(pack, coverOnly);
    if (error)
        packClose(pack);
    return error;
}

const char *packOpen(Pack *pack, const char *path)
{
    return openPack(pack, path, false);
}

const char *packOpenCover(Pack *pack, const char *path)
{
    return openPack(pack, path, true);
}

static const char *loadLanguage(Pack *pack, const PackLanguage *language)
{
    // None of these exceed the budget, so this does not wrap.
    uint64_t count = (uint64_t)language->labels + pack->cardCount + pack->setCount + pack->deckCount +
                     (uint64_t)pack->rowCount * pack->propertyCount;
    if (count * 4 > PACK_MAX_INDEX_SIZE || language->textLength > PACK_MAX_INDEX_SIZE)
        return "The language is too large for this console";
    uint32_t length = (uint32_t)count * 4;
    if (!inside(&pack->languageIndexes, language->index, length) || language->textLength == 0 ||
        !inside(&pack->languageTexts, language->textOffset, language->textLength))
        return "The pack is damaged (languages)";
    uint32_t *translated = malloc(length ? length : 1);
    char *translations = malloc(language->textLength);
    pack->translated = translated;
    pack->translations = translations;
    pack->labelCount = language->labels;
    if (!translated || !translations)
        return "Not enough memory";
    if (!readAt(pack->file, pack->languageIndexes.offset + language->index, translated, length) ||
        !readAt(pack->file, pack->languageTexts.offset + language->textOffset, translations, language->textLength))
        return "The pack could not be read";
    bool valid = translations[language->textLength - 1] == '\0';
    for (uint32_t i = 0; i < count && valid; i++)
        valid = translated[i] == PACK_NONE || translated[i] < language->textLength;
    return valid ? NULL : "The pack is damaged (languages)";
}

static void closeLanguage(Pack *pack)
{
    free((void *)pack->translated);
    free((void *)pack->translations);
    pack->translated = NULL;
    pack->translations = NULL;
    pack->labelCount = 0;
}

const char *packSetLanguage(Pack *pack, int language)
{
    closeLanguage(pack);
    if (language < 0 || (uint32_t)language >= pack->languageCount)
        return NULL;
    const char *error = loadLanguage(pack, &pack->languages[language]);
    if (error)
        closeLanguage(pack);
    return error;
}

void packClose(Pack *pack)
{
    closeLanguage(pack);
    free((void *)pack->languages);
    if (pack->file)
        fclose(pack->file);
    free((void *)pack->meta);
    free((void *)pack->strings);
    free((void *)pack->sets);
    free((void *)pack->backs);
    free((void *)pack->cards);
    free((void *)pack->properties);
    free((void *)pack->rawProperties);
    free((void *)pack->decks);
    free((void *)pack->deckCards);
    free((void *)pack->images);
    memset(pack, 0, sizeof *pack);
}

size_t packReadImage(Pack *pack, uint32_t image, bool zoom, void *buffer, size_t capacity)
{
    const PackImage *record = &pack->images[image];
    uint32_t length = zoom ? record->zoomLength : record->thumbLength;
    uint32_t offset = zoom ? pack->zooms.offset + record->zoomOffset : pack->thumbs.offset + record->thumbOffset;
    return length <= capacity && readAt(pack->file, offset, buffer, length) ? length : 0;
}
