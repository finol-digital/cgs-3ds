// SPDX-License-Identifier: MIT

#include "decks.h"

#include "save.h"
#include "text.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define EXTENSION ".txt"
#define PATH 480

static bool deckPath(char out[PATH], const char *folder, const char *name)
{
    int length = snprintf(out, PATH, "%s/%s" EXTENSION, folder, name);
    return length > 0 && length < PATH;
}

static int compareEntries(const void *a, const void *b)
{
    const DeckEntry *entryA = a, *entryB = b;
    int order = strcasecmp(entryA->name, entryB->name);
    return order ? order : strcmp(entryA->name, entryB->name);
}

int decksFind(const Game *game, const char *folder, DeckEntry entries[DECKS_MAX])
{
    int count = 0;
    const size_t end = strlen(EXTENSION);
    DIR *directory = opendir(folder); // there is none before the first deck is saved
    struct dirent *entry;
    while (directory && count < DECKS_MAX && (entry = readdir(directory))) {
        size_t length = strlen(entry->d_name);
        if (length <= end || length - end >= DECK_NAME || entry->d_name[0] == '.' ||
            strcasecmp(entry->d_name + length - end, EXTENSION) != 0)
            continue;
        textCopy(entries[count].name, DECK_NAME, entry->d_name, length - end);
        entries[count++].builtIn = PACK_NONE;
    }
    if (directory)
        closedir(directory);
    qsort(entries, count, sizeof *entries, compareEntries);
    for (uint32_t i = 0; i < game->pack.deckCount && count < DECKS_MAX; i++) {
        const char *name = packString(&game->pack, game->pack.decks[i].name);
        textCopy(entries[count].name, DECK_NAME, name, strlen(name));
        entries[count++].builtIn = i;
    }
    return count;
}

const char *decksTitle(const Game *game, const DeckEntry *entry)
{
    return entry->builtIn == PACK_NONE ? entry->name : packDeckName(&game->pack, entry->builtIn);
}

uint32_t decksId(const DeckEntry *entry)
{
    if (entry->builtIn != PACK_NONE)
        return entry->builtIn;
    uint32_t hash = 2166136261u; // FNV-1a
    for (const char *c = entry->name; *c; c++)
        hash = (hash ^ (unsigned char)*c) * 16777619u;
    hash |= SAVE_PLAYER_DECK;
    return hash == PACK_NONE ? SAVE_PLAYER_DECK : hash;
}

const char *decksLoad(const Game *game, const char *folder, const DeckEntry *entry, Deck *deck, DeckMissing *missing)
{
    if (entry->builtIn != PACK_NONE) {
        deckReadBuiltIn(deck, game, entry->builtIn, missing);
        return NULL;
    }
    static char text[DECKS_TEXT];
    const char *error = decksReadText(folder, entry->name, text);
    if (error)
        return error;
    strcpy(deck->name, entry->name);
    deckRead(deck, game, text, missing);
    return NULL;
}

void decksSafeName(char *name)
{
    for (char *c = name; *c; c++)
        if ((unsigned char)*c < ' ' || strchr("\"<>|:*?\\/", *c))
            *c = '_';
    // The SD card's file system drops these at the end, and files starting with a dot are not listed.
    size_t length = strlen(name), start = strspn(name, " .");
    while (length > start && (name[length - 1] == ' ' || name[length - 1] == '.'))
        length--;
    memmove(name, name + start, length - start);
    name[length - start] = '\0';
    if (!*name)
        strcpy(name, DECK_UNTITLED);
}

bool decksExists(const char *folder, const char *name)
{
    char path[PATH];
    return deckPath(path, folder, name) && saveExists(path);
}

const char *decksReadText(const char *folder, const char *name, char text[DECKS_TEXT])
{
    char path[PATH];
    FILE *file = deckPath(path, folder, name) ? fopen(path, "rb") : NULL;
    if (!file)
        return "The deck could not be read";
    size_t length = fread(text, 1, DECKS_TEXT, file);
    bool failed = ferror(file);
    fclose(file);
    if (failed)
        return "The deck could not be read";
    if (length == DECKS_TEXT)
        return "The deck is too large";
    text[length] = '\0';
    return NULL;
}

bool decksWriteText(const char *folder, const char *name, const char *text)
{
    char path[PATH];
    mkdir(folder, 0777); // may be there already
    return deckPath(path, folder, name) && saveWrite(path, (const uint8_t *)text, strlen(text));
}

bool decksDelete(const char *folder, const char *name)
{
    char path[PATH];
    return deckPath(path, folder, name) && remove(path) == 0;
}

void decksDeleteAll(const char *folder)
{
    static DeckEntry entries[DECKS_MAX];
    static const Game none;
    int count;
    while ((count = decksFind(&none, folder, entries)) > 0)
        for (int i = 0; i < count; i++)
            if (!decksDelete(folder, entries[i].name))
                return;
    rmdir(folder);
}
