// SPDX-License-Identifier: MIT
//
// Tests search.c and text.c on a PC with a made-up game:
//   cc -std=c11 -Wall -Wextra -o search_test app/tests/search_test.c app/source/{search,text}.c
//   ./search_test

#include "../source/search.h"
#include "../source/text.h"

#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

enum { KIND, POWER, FOIL, RULES, COUNT };

// name, id, set, row, shown and raw properties. In the order of the game's data.
static const struct {
    const char *name, *id;
    uint32_t set, row;
    const char *shown[COUNT], *raw[COUNT];
} s_data[] = {
    {"Red Dragon", "a1", 0, 0, {"Fire", "5", "true", "Draw a card"}, {"fire", "5", "true", "Draw a card"}},
    {"Red Dragon", "a1.ALT", 0, 0, {"Fire", "5", "true", "Draw a card"}, {"fire", "5", "true", "Draw a card"}},
    {"Élan", "b1", 0, 1, {"Fire | Water", "-2", "No", ""}, {"fire | water", "-2", "No", ""}},
    {"Dragonfly", "c1", 1, 2, {"None", "0x10", "Y", "a card. Draw"}, {"", "0x10", "Y", "a card. Draw"}},
    {"Red Dragon", "a2", 1, 3, {"Water", "", "", ""}, {"0x2", "", "", ""}},
};
#define CARDS (sizeof s_data / sizeof *s_data)

static char s_strings[1024];
static uint32_t s_stringsLength = 1;

static uint32_t string(const char *text)
{
    for (uint32_t i = 0; i < s_stringsLength; i += strlen(s_strings + i) + 1)
        if (strcmp(s_strings + i, text) == 0)
            return i;
    uint32_t offset = s_stringsLength;
    strcpy(s_strings + offset, text);
    s_stringsLength += strlen(text) + 1;
    return offset;
}

static Game s_game;
static Search s_search;
static bool s_hideReprints = true;

// The ids of the cards found.
static const char *find(const char *query)
{
    static char ids[128];
    Filters filters;
    uint32_t results[CARDS];
    filtersParse(&filters, query);
    int count = searchCards(&s_search, &filters, s_hideReprints, results);
    ids[0] = '\0';
    for (int i = 0; i < count; i++) {
        strcat(ids, i ? " " : "");
        strcat(ids, packString(&s_game.pack, s_game.pack.cards[results[i]].id));
    }
    return ids;
}

#define FINDS(query, ids) CHECK(strcmp(find(query), ids) == 0)

static const char *format(const char *query)
{
    static char text[SEARCH_QUERY];
    Filters filters;
    filtersParse(&filters, query);
    filtersFormat(&filters, text, sizeof text);
    return text;
}

static void testSearch(void)
{
    static PackCard cards[CARDS];
    static uint32_t shown[CARDS * COUNT], raw[CARDS * COUNT];
    static GameChoice kinds[] = {{"fire", "Fire", 1, false}, {"water", "Water", 2, false}, {"None", "None", 4, true}};
    const PackSet sets[] = {{string("BASE"), 0}, {string("Second Set"), 0}};
    for (uint32_t i = 0; i < CARDS; i++) {
        // Packs are sorted by name, so not in this order.
        cards[CARDS - 1 - i] = (PackCard){.id = string(s_data[i].id), .name = string(s_data[i].name),
                                          .set = s_data[i].set, .row = s_data[i].row, .order = s_data[i].row};
        for (int p = 0; p < COUNT; p++) {
            shown[s_data[i].row * COUNT + p] = string(s_data[i].shown[p]);
            raw[s_data[i].row * COUNT + p] = string(s_data[i].raw[p]);
        }
    }
    PackCard first = cards[4]; // cards with the same order keep that of the pack
    cards[4] = cards[3];
    cards[3] = first;
    s_game = (Game){
        .pack = {.strings = s_strings, .sets = sets, .cards = cards, .properties = shown, .rawProperties = raw,
                 .stringsLength = s_stringsLength, .setCount = 2, .cardCount = CARDS, .rowCount = 4,
                 .propertyCount = COUNT},
        .propertyCount = COUNT,
        .properties = {{.name = "kind", .type = PROPERTY_ENUM, .displayEmpty = "None", .choices = kinds,
                        .choiceCount = 3, .emptyFlag = 4},
                       {.name = "power", .type = PROPERTY_INTEGER},
                       {.name = "foil", .type = PROPERTY_BOOLEAN},
                       {.name = "Card Rules", .type = PROPERTY_TEXT}},
        .cardNameIsUnique = true,
    };
    CHECK(searchOpen(&s_search, &s_game));

    FINDS("", "a1 b1 c1");
    FINDS("dragon", "a1 c1");
    FINDS("DRAGON red", "a1");
    FINDS("  \"red dragon\"  ", "a1");
    FINDS("éLAN", "b1");
    FINDS("nothing", "");
    FINDS("id:B", "b1");
    FINDS("set:second", "c1");
    FINDS("\"set:second set\"", "c1");
    FINDS("back:x", "a1 b1 c1");
    FINDS("\"Card Rules:DRAW A\"", "a1");
    FINDS("kind:water", "b1");
    FINDS("kind:none", "c1");
    FINDS("Kind:fire", ""); // names of properties have to be exact
    FINDS("power>=5", "a1 c1");
    FINDS("power<=5 power>=-2", "a1 b1");
    FINDS("power>=x", "");
    FINDS("other<=0 other>=0", "a1 b1 c1");
    FINDS("is:foil", "a1 c1");
    FINDS("not:foil", "b1");
    FINDS("kind=1", "a1 b1");
    FINDS("kind=2", "b1");
    FINDS("kind=4", "c1");
    FINDS("kind=6", "b1");
    FINDS("kind=0", "");
    FINDS("power=5", "");
    FINDS("kind=1 dragon", "a1");

    // Text is also found in the current language, but not other values. One label comes first.
    static uint32_t translated[1 + CARDS + 2 + 4 * COUNT];
    static const char translations[] = "\0Rote Ameise\0Zieh eine Karte\0Feuer";
    memset(translated, 0xFF, sizeof translated);
    translated[1 + 3] = 1; // a1
    translated[1 + CARDS + 2 + RULES] = 13;
    translated[1 + CARDS + 2 + KIND] = 29;
    CHECK(strcmp(s_game.pack.strings + cards[3].id, "a1") == 0);
    FINDS("ameise", "");
    s_game.pack.translated = translated;
    s_game.pack.translations = translations;
    s_game.pack.labelCount = 1;
    FINDS("ameise", "a1");
    FINDS("dragon ROTE", "a1"); // each word in either
    FINDS("dragon", "a1 c1");
    FINDS("\"Card Rules:karte\"", "a1");
    FINDS("\"Card Rules:draw a\"", "a1");
    FINDS("kind:feuer", "a1");
    FINDS("kind:fire", "a1 b1");
    translated[1 + CARDS + 1] = 29;
    CHECK(strcmp(packSetName(&s_game.pack, 1), "Feuer") == 0 && strcmp(packSetName(&s_game.pack, 0), "") == 0);
    s_game.pack.translated = NULL;

    s_hideReprints = false;
    FINDS("dragon", "a1 a1.ALT c1 a2");
    FINDS("kind=2", "b1 a2");
    searchClose(&s_search);

    // Without unique names, only other backs are reprints.
    s_hideReprints = true;
    s_game.cardNameIsUnique = false;
    CHECK(searchOpen(&s_search, &s_game));
    FINDS("", "a1 b1 c1 a2");
    searchClose(&s_search);
}

static void testQueries(void)
{
    CHECK(strcmp(format("kind=1 power<=3 not:foil b set:X a power>=1 rules:\"draw a\" id:7"),
                 "b a id:7 set:X \"rules:draw a\" not:foil power>=1 power<=3 kind=1") == 0);
    CHECK(strcmp(format("\"Card Rules:x\" \"is:Is Foil\" one\"two"), "onetwo \"Card Rules:x\" \"is:Is Foil\"") == 0);
    CHECK(strcmp(format(format("\"a b:c d\" \"e f=2\"")), "\"a b:c d\" \"e f=2\"") == 0);
    CHECK(strcmp(format("a:1 a:2"), "a:2") == 0);
    CHECK(strcmp(format(""), "") == 0);

    // Too much of everything is left out.
    char big[4096] = "";
    for (int i = 0; i < 100; i++)
        snprintf(big + strlen(big), sizeof big - strlen(big), "property%d:value%d nameé ", i, i);
    CHECK(strlen(format(big)) < SEARCH_QUERY);
    memset(big, 'x', sizeof big - 1);
    CHECK(strlen(format(big)) < SEARCH_QUERY);

    Filters filters = {0};
    filtersAdd(&filters, TERM_ENUM, "a")->number = 1;
    filtersAdd(&filters, TERM_ENUM, "b")->number = 2;
    filtersAdd(&filters, TERM_TEXT, "a");
    filtersRemove(&filters, TERM_ENUM, "a");
    CHECK(filters.termCount == 2 && !filtersFind(&filters, TERM_ENUM, "a"));
    CHECK(filtersFind(&filters, TERM_ENUM, "b")->number == 2);
}

static void testText(void)
{
    int32_t number = 0;
    CHECK(textInteger(" -12 ", 5, &number) && number == -12);
    CHECK(textInteger("-2147483648", 11, &number) && number == INT32_MIN);
    CHECK(!textInteger("2147483648", 10, &number) && !textInteger("", 0, &number) && !textInteger("1a", 2, &number));
    CHECK(textContains("ŻÓŁW", "żółw") && textContains("ДРАКОН", "дракон") && textContains("ΑΒΓ", "αβγ"));
    CHECK(!textContains("abc", "abcd") && textContains("", ""));
    char out[4];
    textCopy(out, sizeof out, "abé", 4);
    CHECK(strcmp(out, "ab") == 0);
    CHECK(!textContains("\xF0", "x") && !textContains("a\xE2\x82", "\xE2\x82\xAC"));
}

static void testLanguages(void)
{
    static const char *const codes[] = {"en", "zh-Hans", "pt-BR", "ES", "eng"};
#define PICKS(wanted, fallback, index) CHECK(textPickLanguage(codes, 5, wanted, fallback) == index)
    PICKS("en", "", 0);
    PICKS("eng", "", 4);
    PICKS("en-GB", "es", 0);
    PICKS("ZH-hans-CN", "", 1);
    PICKS("zh-Hant", "en", 0); // another script is no help
    PICKS("pt", "en", 2);
    PICKS("es-419", "", 3);
    PICKS("fr", "", -1);
    PICKS("fr", "xx", -1);
    PICKS("", "en", 0);
    PICKS("-", "", -1);
    CHECK(textPickLanguage(codes, 0, "en", "en") == -1);
}

int main(void)
{
    testSearch();
    testQueries();
    testText();
    testLanguages();
    printf("search: ok\n");
    return 0;
}
