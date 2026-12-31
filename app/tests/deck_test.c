// SPDX-License-Identifier: MIT
//
// Tests deck.c and decks.c on a PC with a made-up game, and the built-in decks of packs:
//   cc -std=gnu11 -Wall -Wextra -o deck_test app/tests/deck_test.c app/source/{deck,decks,text,pack,save,table,setup,search}.c -lm
//   ./deck_test packs/*.cgspack

#include "../source/decks.h"
#include "../source/setup.h"
#include "../source/text.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

// name, id, set, back, position in the game's data, kind, reprint. Sorted by name, then set and id.
static const struct {
    const char *name, *id;
    uint32_t set, back, order;
    const char *kind;
    bool reprint;
} s_data[] = {
    {"1 Circle", "c1", 0, PACK_NONE, 0, "Tile", false},
    {"7 Wonders", "w7", 0, PACK_NONE, 1, "Card", false},
    {"Ace", "ace", 0, PACK_NONE, 2, "Card", false},
    {"Ace", "ace.DARK", 0, 0, 2, "Card", true},
    {"Ace", "ace2", 1, PACK_NONE, 9, "Card", true},
    {"Ace", "ace3", 1, PACK_NONE, 10, "Card", true}, // can only be told by its id
    {"Fire (BASE)", "f1", 1, PACK_NONE, 3, "Card", false},
    {"Hero", "h1", 0, PACK_NONE, 4, "Hero | Card", false},
    {"Token", "t1", 0, PACK_NONE, 5, "Token", false},
    {"Élan", "e1", 0, PACK_NONE, 6, "Card", false},
};
#define CARDS (int)(sizeof s_data / sizeof *s_data)

static char s_strings[1024];
static uint32_t s_stringsLength = 1;

static uint32_t string(const char *text)
{
    uint32_t offset = s_stringsLength;
    strcpy(s_strings + offset, text);
    s_stringsLength += strlen(text) + 1;
    return offset;
}

static Game s_game;
static bool s_reprint[CARDS];
static Deck s_deck, s_other;
static DeckMissing s_missing;

static void makeGame(void)
{
    static PackCard cards[CARDS];
    static uint32_t kinds[CARDS];
    static PackSet sets[2];
    static PackBack backs[1];
    static PackDeck decks[1];
    static const PackDeckCard deckCards[] = {{2, 2}, {8, 1}};
    sets[0].code = string("BASE");
    sets[1].code = string("Second Set");
    backs[0].id = string("DARK");
    decks[0] = (PackDeck){string("Starter"), 0, 2};
    for (int i = 0; i < CARDS; i++) {
        cards[i] = (PackCard){.id = string(s_data[i].id), .name = string(s_data[i].name), .set = s_data[i].set,
                              .back = s_data[i].back, .row = i, .order = s_data[i].order};
        kinds[i] = string(s_data[i].kind);
        s_reprint[i] = s_data[i].reprint;
    }
    s_game = (Game){
        .pack = {.strings = s_strings, .sets = sets, .backs = backs, .cards = cards, .properties = kinds,
                 .decks = decks, .deckCards = deckCards, .setCount = 2, .backCount = 1, .cardCount = CARDS,
                 .rowCount = CARDS, .propertyCount = 1, .deckCount = 1, .deckCardCount = 2},
        .propertyCount = 1,
        .properties = {{.name = "kind", .type = PROPERTY_ENUM}},
        .originalName = "Test",
        .cardNameIsUnique = true,
        .deckIdIsSet = true,
    };
}

// The ids of the cards read, and what is missing.
static const char *readDeck(const char *text)
{
    static char out[1024];
    deckRead(&s_deck, &s_game, text, &s_missing);
    out[0] = '\0';
    for (int i = 0; i < s_deck.count; i++)
        snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s", i ? " " : "", s_data[s_deck.cards[i]].id);
    for (int i = 0; i < s_missing.kinds && i < DECK_MAX_MISSING; i++)
        snprintf(out + strlen(out), sizeof out - strlen(out), "%s-%dx%s", out[0] ? " " : "",
                 s_missing.list[i].count, s_missing.list[i].name);
    return out;
}

#define READS(text, ids)                                                      \
    do {                                                                      \
        const char *got = readDeck(text);                                     \
        if (strcmp(got, ids) != 0)                                            \
            fprintf(stderr, "read \"%s\"\n", got);                            \
        CHECK(strcmp(got, ids) == 0);                                         \
    } while (0)

static void testRead(void)
{
    READS("", "");
    READS("ace", "ace");
    READS("\xEF\xBB\xBF" "2 Ace\r\n\r\n  1  hero  \r\n", "ace ace h1");
    READS("2x Ace\nx2 Token\n", "ace ace t1 t1");
    READS("# no\n// no\n### Test Deck: x\n1 Ace", "ace");
    READS("1 Ace <DARK>", "ace.DARK");
    READS("1 Ace <DARK> (BASE)\n1 Ace (BASE) <DARK>", "ace.DARK ace.DARK");
    READS("1 Ace (Second Set)", "ace2");
    READS("1 Ace (Third)", "-1xAce (Third)");
    READS("2 [ace3] Ace\n[ace.DARK]\n1 [ace] <DARK>", "ace3 ace3 ace.DARK ace.DARK");
    READS("1 [zzz] Ace", "-1xzzz");
    READS("1 1 Circle\n1 Circle\n7 Wonders\n2 7 wonders", "c1 c1 w7 w7 w7");
    READS("1 Fire (BASE)", "f1"); // BASE is a set too, but there is no Fire in it
    READS("1 éLAN", "e1");
    READS("3 Nobody\n1 Ace\n2 Nobody", "ace -5xNobody");
    READS("0 Ace\n-3 Ace\n1", "-1x1");
    READS("1 Ace\nSideboard\n1 Hero\n\n1 Token", "ace t1");
    READS("()\n<>\n[\n[]\nx\n (BASE)", "-1x() -1x<> -1x[ -1x -1xx -1x(BASE)");

    readDeck("999999 Ace\n5 Hero");
    CHECK(s_deck.count == DECK_MAX_CARDS && s_missing.excess == 999999 - DECK_MAX_CARDS + 5);
    readDeck("2147483647 Ace\n2147483647 Ace\n2147483647 No\n2147483647 No");
    CHECK(s_missing.excess > 0 && s_missing.count > 0);
    char many[4096] = "";
    for (int i = 0; i < 50; i++)
        snprintf(many + strlen(many), sizeof many - strlen(many), "1 No%d\n", i);
    readDeck(many);
    CHECK(s_missing.kinds == 50 && s_missing.count == 50);
    memset(many, 'x', sizeof many - 1);
    readDeck(many);
    CHECK(s_missing.count == 1);

    // Ids can come first without brackets if names are not unique.
    s_game.cardNameIsUnique = false;
    READS("2 ace3\n1 w7 whatever\n1 Hero", "ace3 ace3 w7 h1");
    s_game.cardNameIsUnique = true;

    // Names in the current language are found too.
    static uint32_t translated[CARDS + 2 + 1 + CARDS];
    memset(translated, 0xFF, sizeof translated);
    translated[7] = 0;
    s_game.pack.translated = translated;
    s_game.pack.translations = "Héroe";
    READS("1 héroe\n1 Hero", "h1 h1");
    s_game.pack.translated = NULL;
}

static char s_text[DECKS_TEXT];

static void testWrite(void)
{
    s_deck.count = 0;
    strcpy(s_deck.name, "Mine");
    static const uint32_t cards[] = {0, 8, 2, 3, 4, 5, 6, 2, 7, 9, 8};
    for (int i = 0; i < 11; i++)
        CHECK(deckInsert(&s_deck, i, cards[i]));
    CHECK(deckWrite(&s_deck, &s_game, s_reprint, s_text, sizeof s_text));
    CHECK(strcmp(s_text, "### Test Deck: Mine\n1 1 Circle\n2 Token\n2 Ace\n1 Ace <DARK>\n1 Ace (Second Set)\n"
                         "1 [ace3] Ace\n1 Fire (BASE)\n1 Hero\n1 Élan\n") == 0);
    s_other = s_deck;
    deckRead(&s_other, &s_game, s_text, &s_missing);
    CHECK(s_missing.count == 0 && s_other.count == 11 && deckSame(&s_deck, &s_other, &s_game));

    // Only what is saved of the order counts.
    s_other = s_deck;
    deckRemove(&s_other, 10);
    CHECK(!deckSame(&s_deck, &s_other, &s_game));
    deckInsert(&s_other, 2, 8);
    CHECK(deckSame(&s_deck, &s_other, &s_game));
    deckRemove(&s_other, 0);
    deckInsert(&s_other, 10, 0);
    CHECK(!deckSame(&s_deck, &s_other, &s_game));

    // Extra cards come first. An enum property only has to contain the value.
    s_game.extraCount = 2;
    s_game.extras[0] = (GameExtra){.group = "Heroes", .value = "Hero"};
    s_game.extras[1] = (GameExtra){.group = "Tokens", .value = "Token"};
    CHECK(deckWrite(&s_deck, &s_game, s_reprint, s_text, sizeof s_text));
    CHECK(strncmp(s_text, "### Test Deck: Mine\n## Tokens\n2 Token\n## Heroes\n1 Hero\n## Main Deck\n1 1 Circle\n", 79) == 0);
    deckRead(&s_other, &s_game, s_text, &s_missing);
    CHECK(s_missing.count == 0 && s_other.count == 11);
    s_game.extraCount = 0;

    s_game.deckIdIsSet = false;
    s_deck.count = 0;
    deckInsert(&s_deck, 0, 4);
    deckInsert(&s_deck, 1, 2);
    CHECK(deckWrite(&s_deck, &s_game, s_reprint, s_text, sizeof s_text));
    CHECK(strcmp(s_text, "### Test Deck: Mine\n1 [ace2] Ace\n1 Ace\n") == 0);
    s_game.deckIdIsSet = true;

    CHECK(!deckWrite(&s_deck, &s_game, s_reprint, s_text, 30) && strlen(s_text) < 30);
    while (s_deck.count < DECK_MAX_CARDS)
        CHECK(deckInsert(&s_deck, 0, 1));
    CHECK(!deckInsert(&s_deck, 0, 1));
}

static void testFiles(void)
{
    char folder[] = "/tmp/deck_test_XXXXXX";
    CHECK(mkdtemp(folder));
    static DeckEntry entries[DECKS_MAX];
    CHECK(decksFind(&s_game, "/nowhere", entries) == 1 && entries[0].builtIn == 0);
    CHECK(decksWriteText(folder, "beta", "1 Ace\n") && decksWriteText(folder, "Alpha", "1 Hero\n1 No\n"));
    CHECK(decksWriteText(folder, "beta", "2 Ace\n")); // replaces it
    CHECK(decksFind(&s_game, folder, entries) == 3);
    CHECK(strcmp(entries[0].name, "Alpha") == 0 && strcmp(entries[1].name, "beta") == 0);
    CHECK(strcmp(entries[2].name, "Starter") == 0 && entries[2].builtIn == 0);
    CHECK(!decksLoad(&s_game, folder, &entries[0], &s_deck, &s_missing) && s_deck.count == 1 && s_missing.count == 1);
    CHECK(!decksLoad(&s_game, folder, &entries[1], &s_deck, &s_missing) && s_deck.count == 2 && s_missing.count == 0);
    CHECK(strcmp(s_deck.name, "beta") == 0);
    CHECK(!decksLoad(&s_game, folder, &entries[2], &s_deck, &s_missing) && s_deck.count == 3);
    CHECK(decksExists(folder, "beta") && decksDelete(folder, "beta") && !decksExists(folder, "beta"));
    CHECK(decksLoad(&s_game, folder, &entries[1], &s_deck, &s_missing));
    memset(s_text, 'x', sizeof s_text - 1);
    CHECK(decksWriteText(folder, "big", s_text) && !decksReadText(folder, "big", s_text));
    decksDeleteAll(folder);
    CHECK(decksFind(&s_game, folder, entries) == 1 && rmdir(folder) != 0);

    static const char *const names[][2] = {{"a/b:c", "a_b_c"}, {" . x. ", "x"}, {"...", "Untitled"}, {"", "Untitled"},
                                           {"é 1", "é 1"}};
    for (int i = 0; i < 5; i++) {
        char name[DECK_NAME];
        strcpy(name, names[i][0]);
        decksSafeName(name);
        CHECK(strcmp(name, names[i][1]) == 0);
    }
}

static const char *stackName(const Table *table, const Setup *setup, int index)
{
    return tableName(table, tableFind(table, setup->stacks[index]));
}

static const TableStack *stackOf(const Table *table, const Setup *setup, int index)
{
    return &table->stacks[tableFind(table, setup->stacks[index])];
}

// Puts decks on a table: heroes and tokens are extras, and the hero starts in play.
static void testSetup(void)
{
    static Table table;
    static Setup setup;
    Search search;
    Game game = s_game;
    const SetupArea area = {.left = -8, .top = -6, .right = 8, .bottom = 6};
    game.cardWidth = 2.5f;
    game.cardHeight = 3.5f;
    game.matWidth = game.matHeight = 36;
    game.gridX = game.gridY = 0.5f;
    game.cardRotationProperty = -1;
    game.extraCount = 3;
    game.extras[0] = (GameExtra){.group = "Heroes", .value = "Hero", .title = "Helden"};
    game.extras[1] = (GameExtra){.group = "Tokens", .value = "Token", .title = "Marken"};
    game.extras[2] = (GameExtra){.group = "Heroes", .value = "Sidekick", .title = "Helden"};
    game.playCardCount = 2;
    game.playCards[0] = (GamePlayCard){.query = "hero", .x = 3, .y = 9, .rotation = 90};
    game.playCards[1] = (GamePlayCard){.query = "ace", .deck = 2};
    game.boardCount = 2;
    strcpy(game.boards[0].card, "nobody");
    strcpy(game.boards[1].card, "h1");
    static PackCard cards[CARDS];
    memcpy(cards, game.pack.cards, sizeof cards);
    for (int i = 0; i < CARDS; i++)
        cards[i].order = cards[i].row = i; // as in real packs
    game.pack.cards = cards;
    game.pack.stringsLength = s_stringsLength;
    CHECK(searchOpen(&search, &game));
    deckRead(&s_deck, &game, "10 Ace\n1 Hero\n2 Token", &s_missing);
    strcpy(s_deck.name, "Mine");

    TableLayout layout = setupLayout(&game);
    tableClear(&table, &layout, 1);
    CHECK(setupDeck(&setup, &table, &game, &search, &s_deck, area) && setup.stackCount == 3);
    CHECK(strcmp(stackName(&table, &setup, 0), "Mine") == 0 && strcmp(stackName(&table, &setup, 1), "Helden") == 0);
    CHECK(strcmp(stackName(&table, &setup, 2), "Marken") == 0 && stackOf(&table, &setup, 2)->count == 2);
    CHECK(stackOf(&table, &setup, 0)->count == 10 && table.deck == setup.stacks[0] && table.boards == 2);
    CHECK(stackOf(&table, &setup, 1)->y == stackOf(&table, &setup, 0)->y);
    CHECK(stackOf(&table, &setup, 1)->x > stackOf(&table, &setup, 0)->x + 2.4f);
    for (int i = 0; i < 3; i++)
        CHECK(tableStackAt(&table, table.stacks[i].x, table.stacks[i].y) == i); // none covers another

    CHECK(setup.playCount == 1);
    setupPlay(&setup, &table);
    CHECK(table.stackCount == 3 && tableFind(&table, setup.stacks[1]) == -1); // the only card of its stack
    CHECK(table.stacks[2].x == 3 && table.stacks[2].y == 9 && table.stacks[2].rotation == 90);
    CHECK(table.cards[table.stacks[2].top].faceUp);

    // The second deck goes to the second block of positions.
    game.positionCount = 6;
    for (int i = 0; i < 6; i++)
        game.positions[i].x = i;
    CHECK(setupDeck(&setup, &table, &game, &search, &s_deck, area));
    for (int i = 0; i < 3; i++)
        CHECK(stackOf(&table, &setup, i)->x == 3 + i && stackOf(&table, &setup, i)->y == 0);
    CHECK(setup.playCount == 2 && table.decksLoaded == 2);

    // Too few positions for that are for one stack after another.
    game.positionCount = 2;
    strcpy(game.deckName, "Library");
    tableClear(&table, &layout, 1);
    CHECK(setupDeck(&setup, &table, &game, &search, &s_deck, area));
    CHECK(stackOf(&table, &setup, 0)->x == 0 && stackOf(&table, &setup, 1)->x == 1);
    CHECK(stackOf(&table, &setup, 2)->x > 2 && strcmp(stackName(&table, &setup, 0), "Library") == 0);

    // In multiplayer, each player has a block, whoever loads first. Decks face the player.
    game.positionCount = 6;
    SetupArea seat = area;
    seat.seat = 2;
    seat.rotation = 180;
    tableClear(&table, &layout, 1);
    CHECK(setupDeck(&setup, &table, &game, &search, &s_deck, seat));
    for (int i = 0; i < 3; i++)
        CHECK(stackOf(&table, &setup, i)->x == 3 + i && stackOf(&table, &setup, i)->rotation == 180);
    CHECK(setup.playCount == 2); // the ace is for the second player
    CHECK(setupDeck(&setup, &table, &game, &search, &s_deck, seat) && stackOf(&table, &setup, 0)->x != 3);
    // Without positions, extra cards go to the right as the player sees it.
    game.positionCount = 0;
    tableClear(&table, &layout, 1);
    CHECK(setupDeck(&setup, &table, &game, &search, &s_deck, (SetupArea){-3, -6, 8, 6, 2, 180}));
    CHECK(stackOf(&table, &setup, 1)->x < stackOf(&table, &setup, 0)->x);
    // Who shares a deck gets the cards for the own seat from it.
    setupShared(&setup, &table, &game, &search, tableFind(&table, setup.stacks[0]), 1);
    CHECK(setup.playCount == 0);
    setupShared(&setup, &table, &game, &search, tableDeck(&table), 2);
    CHECK(setup.playCount == 1);
    setupPlay(&setup, &table);
    CHECK(table.stacks[tableDeck(&table)].count == 9);

    s_deck.count = 0;
    CHECK(!setupDeck(&setup, &table, &game, &search, &s_deck, area));
    s_deck.count = TABLE_MAX_CARDS;
    CHECK(!setupDeck(&setup, &table, &game, &search, &s_deck, area));

    CHECK(setupRotation(&game, 0) == 0);
    game.cardRotation = -90;
    CHECK(setupRotation(&game, 0) == -90);
    searchClose(&search);
}

// Every built-in deck, and a deck of all cards, must be the same after saving and reading it.
static void testPack(const char *path)
{
    static Game game;
    memset(&game, 0, sizeof game);
    CHECK(!packOpen(&game.pack, path));
    const Pack *pack = &game.pack;
    game.cardNameIsUnique = game.deckIdIsSet = true;
    strcpy(game.originalName, "Pack");
    bool *reprint = calloc(pack->cardCount + 1, sizeof *reprint);
    for (uint32_t i = 0; i < pack->cardCount; i++)
        for (uint32_t j = 0; j < i; j++)
            reprint[i] |= pack->cards[i].name == pack->cards[j].name;
    for (uint32_t deck = 0; deck <= pack->deckCount; deck++) {
        if (deck < pack->deckCount) {
            deckReadBuiltIn(&s_deck, &game, deck, &s_missing);
        } else {
            strcpy(s_deck.name, "All cards");
            s_deck.count = 0;
            for (uint32_t i = 0; i < pack->cardCount && i < DECK_MAX_CARDS; i++)
                deckInsert(&s_deck, i, i);
        }
        CHECK(deckWrite(&s_deck, &game, reprint, s_text, sizeof s_text));
        deckRead(&s_other, &game, s_text, &s_missing);
        CHECK(s_missing.count == 0 && deckSame(&s_deck, &s_other, &game));
        printf("%s: %d cards, ok\n", s_deck.name, s_deck.count);
    }
    free(reprint);
    packClose(&game.pack);
}

int main(int argc, char **argv)
{
    makeGame();
    testRead();
    testWrite();
    testFiles();
    testSetup();
    for (int i = 1; i < argc; i++)
        testPack(argv[i]);
    printf("deck: ok\n");
    return 0;
}
