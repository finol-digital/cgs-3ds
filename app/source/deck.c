// SPDX-License-Identifier: MIT

#include "deck.h"

#include "text.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define LINE 512

bool deckInsert(Deck *deck, int index, uint32_t card)
{
    if (deck->count == DECK_MAX_CARDS)
        return false;
    memmove(&deck->cards[index + 1], &deck->cards[index], (deck->count - index) * sizeof *deck->cards);
    deck->cards[index] = card;
    deck->count++;
    return true;
}

void deckRemove(Deck *deck, int index)
{
    deck->count--;
    memmove(&deck->cards[index], &deck->cards[index + 1], (deck->count - index) * sizeof *deck->cards);
}

// --- Finding cards ---

// How the converter sorts names, as far as ASCII goes.
static int compareNames(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = *a, y = *b;
        x = x >= 'a' && x <= 'z' ? x - 32 : x;
        y = y >= 'a' && y <= 'z' ? y - 32 : y;
        if (x != y || x == '\0')
            return x - y;
    }
}

static const char *cardName(const Pack *pack, uint32_t card)
{
    return packString(pack, pack->cards[card].name);
}

static const char *cardBack(const Pack *pack, uint32_t card)
{
    uint32_t back = pack->cards[card].back;
    return back == PACK_NONE ? "" : packString(pack, pack->backs[back].id);
}

static const char *cardSet(const Pack *pack, uint32_t card)
{
    return packString(pack, pack->sets[pack->cards[card].set].code);
}

// Whether the card comes before the best one so far in the game's data, and has this set and back if
// they are given.
static bool isBetter(const Pack *pack, uint32_t card, uint32_t best, const char *set, const char *back)
{
    if ((*set && !textSame(cardSet(pack, card), set)) || (*back && !textSame(cardBack(pack, card), back)))
        return false;
    return best == PACK_NONE || pack->cards[card].order < pack->cards[best].order;
}

static uint32_t findByName(const Pack *pack, const char *name, const char *set, const char *back)
{
    uint32_t best = PACK_NONE;
    if (!*name)
        return best;
    uint32_t low = 0, high = pack->cardCount;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (compareNames(cardName(pack, middle), name) < 0)
            low = middle + 1;
        else
            high = middle;
    }
    if (low < pack->cardCount && textSame(cardName(pack, low), name)) {
        while (low > 0 && textSame(cardName(pack, low - 1), name))
            low--;
        for (; low < pack->cardCount && textSame(cardName(pack, low), name); low++)
            if (isBetter(pack, low, best, set, back))
                best = low;
        return best;
    }
    // Names with other letters may be sorted differently.
    for (uint32_t i = 0; i < pack->cardCount; i++)
        if (textSame(cardName(pack, i), name) && isBetter(pack, i, best, set, back))
            best = i;
    for (uint32_t i = 0; pack->translated && best == PACK_NONE && i < pack->cardCount; i++)
        if (textSame(packCardName(pack, &pack->cards[i]), name) && isBetter(pack, i, best, set, back))
            best = i;
    return best;
}

static uint32_t findById(const Pack *pack, const char *id)
{
    for (uint32_t i = 0; i < pack->cardCount; i++)
        if (strcmp(packString(pack, pack->cards[i].id), id) == 0)
            return i;
    return PACK_NONE;
}

static bool isSet(const Pack *pack, const char *code)
{
    for (uint32_t i = 0; i < pack->setCount; i++)
        if (strcmp(packString(pack, pack->sets[i].code), code) == 0)
            return true;
    return false;
}

static bool isBack(const Pack *pack, const char *id)
{
    for (uint32_t i = 0; i < pack->backCount; i++)
        if (strcmp(packString(pack, pack->backs[i].id), id) == 0)
            return true;
    return false;
}

// --- Reading ---

// Removes spaces at both ends.
static char *trim(char *text)
{
    while (*text == ' ' || (*text >= '\t' && *text <= '\r'))
        text++;
    size_t length = strlen(text);
    while (length > 0 && (text[length - 1] == ' ' || (text[length - 1] >= '\t' && text[length - 1] <= '\r')))
        text[--length] = '\0';
    return text;
}

// Takes something like " (this)" off the end if it is known, and returns the part inside, or NULL.
static char *takeEnd(char *line, char open, char close, const Pack *pack, bool (*isKnown)(const Pack *, const char *))
{
    size_t length = strlen(line);
    char *start = strrchr(line, open);
    if (length < 4 || line[length - 1] != close || !start || start == line || start[-1] != ' ')
        return NULL;
    line[length - 1] = '\0';
    if (!isKnown(pack, start + 1)) {
        line[length - 1] = close;
        return NULL;
    }
    start[-1] = '\0';
    trim(line);
    return start + 1;
}

// Takes a quantity such as 4, 4x or x4 off the start. Returns 1 if there is none.
static int32_t takeCount(char **line)
{
    size_t length = strcspn(*line, " ");
    const char *number = *line;
    size_t digits = length;
    if (digits > 1 && number[0] == 'x') {
        number++;
        digits--;
    } else if (digits > 1 && number[digits - 1] == 'x') {
        digits--;
    }
    int32_t count;
    if ((*line)[length] == '\0' || !textInteger(number, digits, &count))
        return 1;
    *line = trim(*line + length);
    return count;
}

// Finds the card of a line, which gets changed. If there is none, name says what was looked for.
static uint32_t parseLine(const Game *game, char *line, int32_t *count, char name[GAME_TEXT])
{
    const Pack *pack = &game->pack;
    char whole[LINE], rest[LINE];
    strcpy(whole, line);
    *count = takeCount(&line);
    strcpy(rest, line);

    char *id = NULL;
    if (*line == '[') {
        char *end = strchr(line, ']');
        if (end && (end[1] == ' ' || end[1] == '\0')) {
            id = line + 1;
            *end = '\0';
            line = end + 1; // with its space, for what follows
        }
    }
    // CGS writes the back before the set, but the other way round is also clear.
    char *set = takeEnd(line, '(', ')', pack, isSet), *back = takeEnd(line, '<', '>', pack, isBack);
    if (!set)
        set = takeEnd(line, '(', ')', pack, isSet);
    line = trim(line);

    uint32_t card = PACK_NONE;
    if (id) {
        if (back) {
            char both[LINE];
            snprintf(both, sizeof both, "%.250s.%.250s", id, back);
            card = findById(pack, both);
        }
        if (card == PACK_NONE)
            card = findById(pack, id);
    } else if (!game->cardNameIsUnique && *line) {
        char first[LINE];
        textCopy(first, sizeof first, line, strcspn(line, " "));
        card = findById(pack, first);
    }
    if (card == PACK_NONE && !id)
        card = findByName(pack, line, set ? set : "", back ? back : "");
    if (card == PACK_NONE && !id) {
        // The name may end with what looks like a set, or start with a number, such as 7 Wonders.
        card = findByName(pack, rest, "", "");
    }
    if (card == PACK_NONE && !id) {
        card = findByName(pack, whole, "", "");
        if (card != PACK_NONE)
            *count = 1;
    }
    if (card == PACK_NONE) {
        const char *wanted = id ? id : line;
        textCopy(name, GAME_TEXT, wanted, strlen(wanted));
    }
    return card;
}

static void addMissing(DeckMissing *missing, const char *name, int count)
{
    missing->count += count;
    for (int i = 0; i < missing->kinds && i < DECK_MAX_MISSING; i++)
        if (strcmp(missing->list[i].name, name) == 0) {
            missing->list[i].count += count;
            return;
        }
    if (missing->kinds < DECK_MAX_MISSING) {
        strcpy(missing->list[missing->kinds].name, name);
        missing->list[missing->kinds].count = count;
    }
    missing->kinds++;
}

static void addCopies(Deck *deck, uint32_t card, uint32_t count, DeckMissing *missing)
{
    uint32_t room = DECK_MAX_CARDS - deck->count, added = count < room ? count : room;
    for (uint32_t i = 0; i < added; i++)
        deck->cards[deck->count++] = card;
    if (count - added > (uint32_t)(INT32_MAX - missing->excess))
        missing->excess = INT32_MAX;
    else
        missing->excess += count - added;
}

void deckRead(Deck *deck, const Game *game, const char *text, DeckMissing *missing)
{
    deck->count = 0;
    *missing = (DeckMissing){0};
    if (strncmp(text, "\xEF\xBB\xBF", 3) == 0) // some editors on PCs write this first
        text += 3;
    bool sideboard = false; // skipped up to an empty line, as in CGS
    while (*text) {
        size_t length = strcspn(text, "\n");
        char buffer[LINE], name[GAME_TEXT];
        textCopy(buffer, sizeof buffer, text, length);
        text += length + (text[length] == '\n');
        char *line = trim(buffer);
        if (textSame(line, "Sideboard") || textSame(line, "Sideboard:") || textSame(line, "# Sideboard"))
            sideboard = true;
        if (!*line)
            sideboard = false;
        if (sideboard || !*line || *line == '#' || strncmp(line, "//", 2) == 0)
            continue;
        int32_t count;
        char copy[LINE];
        strcpy(copy, line);
        uint32_t card = parseLine(game, copy, &count, name);
        if (count <= 0)
            continue;
        if (card != PACK_NONE)
            addCopies(deck, card, count, missing);
        else
            addMissing(missing, name, count < 10000 ? count : 10000);
    }
}

void deckReadBuiltIn(Deck *deck, const Game *game, uint32_t builtIn, DeckMissing *missing)
{
    const Pack *pack = &game->pack;
    const PackDeck *from = &pack->decks[builtIn];
    const char *name = packString(pack, from->name);
    textCopy(deck->name, sizeof deck->name, name, strlen(name));
    deck->count = 0;
    *missing = (DeckMissing){0};
    for (uint32_t i = 0; i < from->count; i++)
        addCopies(deck, pack->deckCards[from->first + i].card, pack->deckCards[from->first + i].count, missing);
}

// --- Writing ---

// A line of the text. Extra cards come first, by group.
typedef struct {
    uint32_t card;
    int count, extra; // the first of game->extras with the group, or -1
} Line;

static int extraOf(const Game *game, uint32_t card)
{
    for (int i = 0; i < game->extraCount; i++) {
        const GameExtra *extra = &game->extras[i];
        const char *value = packProperty(&game->pack, &game->pack.cards[card], extra->property);
        bool matches = game->properties[extra->property].type == PROPERTY_ENUM ? strstr(value, extra->value) != NULL
                                                                                : strcmp(value, extra->value) == 0;
        for (int first = 0; matches && first <= i; first++)
            if (strcmp(game->extras[first].group, extra->group) == 0)
                return first;
    }
    return -1;
}

// Counts the copies of each card, in the order of the text. Needs room for all cards.
static int countLines(const Deck *deck, const Game *game, Line *lines)
{
    static Line found[DECK_MAX_CARDS];
    int count = 0, sorted = 0;
    for (int i = 0; i < deck->count; i++) {
        int line = 0;
        while (line < count && found[line].card != deck->cards[i])
            line++;
        if (line == count)
            found[count++] = (Line){deck->cards[i], 0, extraOf(game, deck->cards[i])};
        found[line].count++;
    }
    for (int i = 0; i < count; i++) {
        int extra = found[i].extra;
        for (int j = i; extra >= 0 && j < count; j++)
            if (found[j].extra == extra) {
                lines[sorted++] = found[j];
                found[j].extra = -2; // done
            }
    }
    for (int i = 0; i < count; i++)
        if (found[i].extra == -1)
            lines[sorted++] = found[i];
    return sorted;
}

typedef struct {
    char *text;
    size_t size, length;
    bool full;
} Output;

static void put(Output *out, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(out->text + out->length, out->size - out->length, format, arguments);
    va_end(arguments);
    if (length < 0 || (size_t)length >= out->size - out->length) {
        out->text[out->length] = '\0';
        out->full = true;
        return;
    }
    out->length += length;
}

// The simplest text that this and CGS read as the same card.
static void formatCard(const Game *game, uint32_t card, bool reprint, char *out, size_t size)
{
    const Pack *pack = &game->pack;
    const char *name = cardName(pack, card), *id = packString(pack, pack->cards[card].id);
    const char *set = cardSet(pack, card), *back = cardBack(pack, card);
    bool needed = reprint || !game->cardNameIsUnique;
    for (int attempt = 0; attempt < 3; attempt++) {
        char line[LINE], missing[GAME_TEXT];
        int length = -1;
        int32_t count;
        if (attempt == 0 && needed && !game->deckIdIsSet)
            break;
        if (attempt == 0)
            length = snprintf(line, sizeof line, needed ? "1 %s (%s)" : "1 %s", name, set);
        else if (*back)
            length = snprintf(line, sizeof line, attempt == 1 ? "1 %s <%s>" : "1 %s <%s> (%s)", name, back, set);
        if (length < 0 || (size_t)length >= sizeof line || (size_t)length >= size)
            continue;
        strcpy(out, line + 2);
        if (parseLine(game, line, &count, missing) == card && count == 1)
            return;
    }
    snprintf(out, size, "[%s] %s", id, name);
}

bool deckWrite(const Deck *deck, const Game *game, const bool *reprint, char *text, size_t size)
{
    static Line lines[DECK_MAX_CARDS];
    Output out = {text, size, 0, false};
    int count = countLines(deck, game, lines), extra = -1;
    put(&out, "### %s Deck: %s\n", game->originalName, deck->name);
    bool hasExtras = count > 0 && lines[0].extra >= 0;
    for (int i = 0; i < count; i++) {
        if (hasExtras && (i == 0 || lines[i].extra != extra))
            put(&out, "## %s\n", lines[i].extra < 0 ? "Main Deck" : game->extras[lines[i].extra].group);
        extra = lines[i].extra;
        char card[LINE];
        formatCard(game, lines[i].card, reprint[lines[i].card], card, sizeof card);
        put(&out, "%d %s\n", lines[i].count, card);
    }
    return !out.full;
}

bool deckSame(const Deck *a, const Deck *b, const Game *game)
{
    static Line linesA[DECK_MAX_CARDS], linesB[DECK_MAX_CARDS];
    if (a->count != b->count)
        return false;
    int count = countLines(a, game, linesA);
    if (count != countLines(b, game, linesB))
        return false;
    for (int i = 0; i < count; i++)
        if (linesA[i].card != linesB[i].card || linesA[i].count != linesB[i].count)
            return false;
    return true;
}
