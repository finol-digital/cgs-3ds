// SPDX-License-Identifier: MIT

#include "search.h"

#include "text.h"

#include <stdlib.h>
#include <string.h>

#define SEPARATOR " | " // between the values of a property

// --- Queries ---

Term *filtersFind(Filters *filters, TermKind kind, const char *property)
{
    for (int i = 0; i < filters->termCount; i++)
        if (filters->terms[i].kind == kind && strcmp(filters->terms[i].property, property) == 0)
            return &filters->terms[i];
    return NULL;
}

Term *filtersAdd(Filters *filters, TermKind kind, const char *property)
{
    Term *term = filtersFind(filters, kind, property);
    if (term || filters->termCount == SEARCH_MAX_TERMS)
        return term;
    term = &filters->terms[filters->termCount++];
    *term = (Term){.kind = kind};
    textCopy(term->property, sizeof term->property, property, strlen(property));
    return term;
}

void filtersRemove(Filters *filters, TermKind kind, const char *property)
{
    Term *term = filtersFind(filters, kind, property);
    if (!term)
        return;
    int after = --filters->termCount - (int)(term - filters->terms);
    memmove(term, term + 1, after * sizeof *term);
}

// The text after a keyword at the start of the word, or NULL.
static const char *after(const char *word, const char *keyword)
{
    size_t length = strlen(keyword);
    return strncmp(word, keyword, length) == 0 ? word + length : NULL;
}

static bool addNumber(Filters *filters, TermKind kind, const char *word, const char *operator)
{
    const char *at = strstr(word, operator);
    int32_t number;
    if (!at || !textInteger(at + strlen(operator), strlen(at + strlen(operator)), &number))
        return false;
    char property[GAME_TEXT];
    textCopy(property, sizeof property, word, at - word);
    Term *term = filtersAdd(filters, kind, property);
    if (term)
        term->number = number;
    return true;
}

static void parseWord(Filters *filters, const char *word)
{
    const char *value;
    if ((value = after(word, "id:"))) {
        textCopy(filters->id, sizeof filters->id, value, strlen(value));
    } else if ((value = after(word, "set:"))) {
        textCopy(filters->set, sizeof filters->set, value, strlen(value));
    } else if ((value = after(word, "back:"))) {
        textCopy(filters->back, sizeof filters->back, value, strlen(value));
    } else if ((value = after(word, "is:")) || (value = after(word, "not:"))) {
        Term *term = filtersAdd(filters, TERM_BOOLEAN, value);
        if (term)
            term->number = word[0] == 'i';
    } else if ((value = strchr(word, ':'))) {
        char property[GAME_TEXT];
        textCopy(property, sizeof property, word, value - word);
        Term *term = filtersAdd(filters, TERM_TEXT, property);
        if (term)
            textCopy(term->text, sizeof term->text, value + 1, strlen(value + 1));
    } else if (!addNumber(filters, TERM_MINIMUM, word, ">=") && !addNumber(filters, TERM_MAXIMUM, word, "<=") &&
               !addNumber(filters, TERM_ENUM, word, "=")) {
        size_t used = strlen(filters->name);
        if (used > 0 && used + 1 < sizeof filters->name)
            filters->name[used++] = ' ';
        textCopy(filters->name + used, sizeof filters->name - used, word, strlen(word));
    }
}

void filtersParse(Filters *filters, const char *query)
{
    memset(filters, 0, sizeof *filters);
    char word[SEARCH_QUERY];
    size_t length = 0;
    bool quoted = false;
    for (;; query++) {
        if (*query == '"') {
            quoted = !quoted && strchr(query + 1, '"'); // a quote without another means nothing
        } else if (*query == '\0' || (*query == ' ' && !quoted)) {
            word[length] = '\0';
            if (length > 0)
                parseWord(filters, word);
            length = 0;
            if (*query == '\0')
                return;
        } else if (length < sizeof word - 1) {
            word[length++] = *query;
        }
    }
}

typedef struct {
    char *text;
    size_t size, length;
} Output;

// Adds a word, with quotes if needed. Leaves it out if it does not fit, as part of it would mean
// something else.
static void addWord(Output *out, const char *start, const char *middle, const char *end)
{
    bool quote = strchr(start, ' ') || strchr(end, ' ');
    size_t length = strlen(start) + strlen(middle) + strlen(end) + (quote ? 2 : 0) + (out->length ? 1 : 0);
    if (length >= out->size - out->length)
        return;
    snprintf(out->text + out->length, out->size - out->length, "%s%s%s%s%s%s", out->length ? " " : "",
             quote ? "\"" : "", start, middle, end, quote ? "\"" : "");
    out->length += length;
}

void filtersFormat(const Filters *filters, char *query, size_t size)
{
    Output out = {query, size, 0};
    textCopy(query, size, filters->name, strlen(filters->name));
    out.length = strlen(query);
    if (filters->id[0])
        addWord(&out, "", "id:", filters->id);
    if (filters->set[0])
        addWord(&out, "", "set:", filters->set);
    if (filters->back[0])
        addWord(&out, "", "back:", filters->back);
    static const char *const operators[] = {":", "", ">=", "<=", "="};
    for (int kind = TERM_TEXT; kind <= TERM_ENUM; kind++)
        for (int i = 0; i < filters->termCount; i++) {
            const Term *term = &filters->terms[i];
            char number[16];
            snprintf(number, sizeof number, "%ld", (long)term->number);
            if ((int)term->kind != kind)
                continue;
            if (kind == TERM_BOOLEAN)
                addWord(&out, "", term->number ? "is:" : "not:", term->property);
            else
                addWord(&out, term->property, operators[kind], kind == TERM_TEXT ? term->text : number);
        }
}

// --- Matching ---

// Also reads hexadecimal numbers with 0x before them.
static bool parseValue(const char *text, size_t length, int32_t *value)
{
    if (length < 2 || text[0] != '0' || text[1] != 'x')
        return textInteger(text, length, value);
    uint32_t number = 0;
    if (length < 3 || length > 10)
        return false;
    for (size_t i = 2; i < length; i++) {
        char c = text[i] | 32;
        if (text[i] >= '0' && text[i] <= '9')
            number = number << 4 | (uint32_t)(text[i] - '0');
        else if (c >= 'a' && c <= 'f')
            number = number << 4 | (uint32_t)(c - 'a' + 10);
        else
            return false;
    }
    *value = (int32_t)number;
    return true;
}

static uint32_t enumFlags(const GameProperty *property, const char *value)
{
    uint32_t flags = 0;
    while (*value) {
        const char *end = strstr(value, SEPARATOR);
        size_t length = end ? (size_t)(end - value) : strlen(value);
        const GameChoice *choice = NULL;
        for (uint32_t i = 0; i < property->choiceCount && !choice; i++)
            if (strlen(property->choices[i].key) == length && memcmp(property->choices[i].key, value, length) == 0)
                choice = &property->choices[i];
        int32_t number;
        if (choice)
            flags |= choice->flag;
        else if (parseValue(value, length, &number))
            flags |= (uint32_t)number;
        value += length + (end ? strlen(SEPARATOR) : 0);
    }
    return flags;
}

static bool isTrue(const char *value)
{
    static const char *const words[] = {"true", "yes", "y", "1"};
    for (int i = 0; i < 4; i++)
        if (strlen(value) == strlen(words[i]) && textContains(value, words[i]))
            return true;
    return false;
}

static bool matchesTerm(const Game *game, const PackCard *card, const Term *term, int index)
{
    const char *shown = index < 0 ? "" : packProperty(&game->pack, card, index);
    const char *raw = index < 0 ? "" : packRawProperty(&game->pack, card, index);
    int32_t number = 0;
    switch (term->kind) {
    case TERM_TEXT:
        return textContains(shown, term->text) ||
               (index >= 0 && textContains(packPropertyText(&game->pack, card, index), term->text));
    case TERM_BOOLEAN:
        return isTrue(raw) == (term->number != 0);
    case TERM_MINIMUM:
        return (parseValue(raw, strlen(raw), &number) ? number : 0) >= term->number;
    case TERM_MAXIMUM:
        return (parseValue(raw, strlen(raw), &number) ? number : 0) <= term->number;
    case TERM_ENUM:
        break;
    }
    if (index < 0 || game->properties[index].type != PROPERTY_ENUM)
        return false;
    const GameProperty *property = &game->properties[index];
    if (enumFlags(property, raw) & (uint32_t)term->number)
        return true;
    // As in CGS, cards without a value are only found on their own, not along with other values.
    return (uint32_t)term->number == property->emptyFlag && strcmp(shown, property->displayEmpty) == 0;
}

static bool matchesName(const char *name, const char *translated, const char *words)
{
    char word[sizeof((Filters *)0)->name];
    while (*words) {
        size_t length = strcspn(words, " ");
        textCopy(word, sizeof word, words, length);
        if (!textContains(name, word) && !textContains(translated, word))
            return false;
        words += length;
        words += strspn(words, " ");
    }
    return true;
}

int searchCards(const Search *search, const Filters *filters, bool hideReprints, uint32_t *results)
{
    const Game *game = search->game;
    const Pack *pack = &game->pack;
    int indexes[SEARCH_MAX_TERMS];
    for (int t = 0; t < filters->termCount; t++) {
        indexes[t] = -1;
        for (uint32_t i = 0; i < game->propertyCount && indexes[t] < 0; i++)
            if (strcmp(game->properties[i].name, filters->terms[t].property) == 0)
                indexes[t] = (int)i;
    }

    int count = 0;
    for (uint32_t i = 0; i < pack->cardCount; i++) {
        const PackCard *card = &pack->cards[search->cards[i]];
        if ((hideReprints && search->reprint[search->cards[i]]) ||
            !matchesName(packString(pack, card->name), packCardName(pack, card), filters->name) ||
            !textContains(packString(pack, card->id), filters->id) ||
            !textContains(packString(pack, pack->sets[card->set].code), filters->set))
            continue;
        bool matches = true;
        for (int t = 0; t < filters->termCount && matches; t++)
            matches = matchesTerm(game, card, &filters->terms[t], indexes[t]);
        if (matches)
            results[count++] = search->cards[i];
    }
    return count;
}

// --- All cards ---

static const PackCard *s_sortCards;

static int compareOrder(const void *a, const void *b)
{
    uint32_t cardA = *(const uint32_t *)a, cardB = *(const uint32_t *)b;
    uint32_t orderA = s_sortCards[cardA].order, orderB = s_sortCards[cardB].order;
    if (orderA != orderB)
        return orderA < orderB ? -1 : 1;
    return (cardA > cardB) - (cardA < cardB);
}

bool searchOpen(Search *search, const Game *game)
{
    const Pack *pack = &game->pack;
    search->game = game;
    search->cards = malloc((pack->cardCount + 1) * sizeof *search->cards);
    search->reprint = calloc(pack->cardCount + 1, sizeof *search->reprint);
    bool *seenRow = calloc(pack->rowCount + 1, sizeof *seenRow);
    // A bit for each byte of the strings. The same name is always the same string.
    uint8_t *seenName = calloc(pack->stringsLength / 8 + 1, 1);
    bool ok = search->cards && search->reprint && seenRow && seenName;
    if (ok) {
        for (uint32_t i = 0; i < pack->cardCount; i++)
            search->cards[i] = i;
        s_sortCards = pack->cards;
        qsort(search->cards, pack->cardCount, sizeof *search->cards, compareOrder);
        for (uint32_t i = 0; i < pack->cardCount; i++) {
            const PackCard *card = &pack->cards[search->cards[i]];
            uint8_t bit = 1 << card->name % 8;
            search->reprint[search->cards[i]] =
                seenRow[card->row] || (game->cardNameIsUnique && (seenName[card->name / 8] & bit));
            seenRow[card->row] = true;
            seenName[card->name / 8] |= bit;
        }
    }
    free(seenRow);
    free(seenName);
    if (!ok)
        searchClose(search);
    return ok;
}

void searchClose(Search *search)
{
    free(search->cards);
    free(search->reprint);
    *search = (Search){0};
}
