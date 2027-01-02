// SPDX-License-Identifier: MIT
//
// Tests table.c and save.c on a PC with real packs:
//   cc -std=c11 -Wall -Wextra -o table_test app/tests/table_test.c app/source/{table,save,text,pack}.c -lm
//   ./table_test packs/*.cgspack

#include "../source/save.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

static Table s_table;
static const GameZone s_zones[] = {
    {.kind = ZONE_ROW, .x = 0, .y = -12, .width = 20, .height = 4, .face = FACE_UP},
    {.kind = ZONE_COLUMN, .x = 15, .y = 0, .width = 3, .height = 12, .rotation = 180, .cardRotation = 90},
    {.kind = ZONE_DICE, .x = -15, .y = 0, .width = 4, .height = 4},
};
static const TableLayout s_layout = {.cardWidth = 2.5f, .cardHeight = 3.5f, .matWidth = 36, .matHeight = 36,
                                     .gridX = 0.5f, .gridY = 0.5f};
static const TableLayout s_zoned = {.cardWidth = 2.5f, .cardHeight = 3.5f, .matWidth = 36, .matHeight = 36,
                                    .gridX = 0.5f, .gridY = 0.5f, .zones = s_zones, .zoneCount = 3};
static const TablePlace s_end = {.kind = IN_HAND, .position = -1};

// Every card must be in exactly one place.
static void checkTable(const Table *table)
{
    static int seen[TABLE_MAX_CARDS];
    memset(seen, 0, sizeof seen);
    int total = 0;
    CHECK(table->handCount >= 1 && table->handCount <= TABLE_MAX_HANDS && table->currentHand < table->handCount);
    for (int h = 0; h < table->handCount; h++) {
        for (int i = 0; i < table->hands[h].count; i++)
            seen[table->hands[h].cards[i]]++;
        total += table->hands[h].count;
    }
    for (int i = 0; i < table->stackCount; i++) {
        int count = 0;
        for (int card = table->stacks[i].top; card >= 0; card = table->cards[card].below) {
            seen[card]++;
            CHECK(++count <= table->cardCount);
        }
        CHECK(count > 0 && count == table->stacks[i].count);
        CHECK(table->stacks[i].zone < 0 || count == 1);
        for (int j = 0; j < i; j++)
            CHECK(table->stacks[i].id != table->stacks[j].id);
        total += count;
    }
    CHECK(total == table->cardCount);
    for (int i = 0; i < table->cardCount; i++)
        CHECK(seen[i] == 1);
}

static uint32_t cardAt(TablePlace place)
{
    return s_table.cards[tableCardAt(&s_table, place)].card;
}

static uint32_t topCard(int stack)
{
    return cardAt((TablePlace){.index = stack});
}

static void testRules(void)
{
    static const uint32_t list[TABLE_MAX_CARDS] = {10, 11, 11, 12};
    tableClear(&s_table, &s_layout, 1);
    CHECK(tableDeck(&s_table) == -1);
    CHECK(tableAddCards(&s_table, list, 4, false, -8, -4) == 0 && s_table.cardCount == 4 && topCard(0) == 10);
    CHECK(tableAddCards(&s_table, list, 0, false, 5, 5) == -1);
    CHECK(tableAddCards(&s_table, list, TABLE_MAX_CARDS, false, 5, 5) == -1); // does not fit
    checkTable(&s_table);

    // A stack that is flipped stays in order, and whichever card is on top is face up. Cards leave it like that.
    const TablePlace top = {.index = 0};
    tableFlip(&s_table, top);
    CHECK(topCard(0) == 10 && tableFaceUp(&s_table, top));
    tableShuffle(&s_table, 0);
    CHECK(tableFaceUp(&s_table, top));
    CHECK(tableSplitTop(&s_table, 0) == 1 && s_table.stacks[1].faceUp && s_table.stacks[0].faceUp);
    tableFlip(&s_table, top);
    CHECK(s_table.stacks[1].faceUp && tableStackOn(&s_table, 1, 0) == 0 && !tableFaceUp(&s_table, top));
    tableClear(&s_table, &s_layout, 1);
    tableAddCards(&s_table, list, 4, false, -8, -4);

    // Taking the top card off and dropping it back.
    int card = tableSplitTop(&s_table, 0);
    CHECK(card == 1 && topCard(1) == 10 && topCard(0) == 11);
    CHECK(tableDropTarget(&s_table, 1).kind == ON_STACK && tableDropTarget(&s_table, 1).index == 0);
    s_table.stacks[1].x += 0.6f;
    tableFlip(&s_table, (TablePlace){.index = 1});
    CHECK(tableDrop(&s_table, 1) == 0 && s_table.stackCount == 1 && topCard(0) == 10);
    CHECK(!s_table.stacks[0].faceUp); // like the rest of the stack

    // Fanned out down the table it stays separate, on the grid.
    card = tableSplitTop(&s_table, 0);
    s_table.stacks[card].y += 1.1f;
    CHECK(tableDrop(&s_table, card) == 1 && s_table.stacks[1].y == -3);
    CHECK(tableStackAt(&s_table, -8, -3) == 1 && tableStackAt(&s_table, -8, -5.5f) == 0);
    CHECK(tableStackAt(&s_table, -6.5f, -4) == -1);
    tableRotate(&s_table, 0, 90);
    CHECK(tableStackAt(&s_table, -6.5f, -4.5f) == 0 && tableStackAt(&s_table, -8, -5.5f) == -1);
    tableTap(&s_table, 0, 90);
    CHECK(s_table.stacks[0].rotation == 0);
    tableTap(&s_table, 0, 90);
    CHECK(s_table.stacks[0].rotation == 90);

    // Cards cannot leave the mat.
    s_table.stacks[1].x = 100;
    CHECK(s_table.stacks[tableDrop(&s_table, 1)].x == 18);

    // The hand.
    TablePlace drawn = tableMove(&s_table, (TablePlace){.index = 1}, s_end);
    CHECK(drawn.kind == IN_HAND && drawn.position == 0 && s_table.hands[0].count == 1 && s_table.stackCount == 1);
    tableMoveAll(&s_table, 0, 0, 0);
    CHECK(s_table.hands[0].count == 4 && s_table.stackCount == 0);
    CHECK(cardAt((TablePlace){.kind = IN_HAND}) == 11 && cardAt((TablePlace){.kind = IN_HAND, .position = 2}) == 12);
    CHECK(cardAt((TablePlace){.kind = IN_HAND, .position = 3}) == 10);
    TablePlace moved = tableMove(&s_table, (TablePlace){.kind = IN_HAND}, (TablePlace){.kind = IN_HAND, .position = 3});
    CHECK(moved.position == 2 && cardAt(moved) == 11 && cardAt((TablePlace){.kind = IN_HAND, .position = 1}) == 12);
    moved = tableMove(&s_table, (TablePlace){.kind = IN_HAND, .position = 3}, (TablePlace){.kind = ON_TABLE, .x = 1});
    CHECK(moved.kind == ON_STACK && topCard(0) == 10 && s_table.stacks[0].x == 1 && s_table.hands[0].count == 3);
    checkTable(&s_table);

    // A card stays face down in the hand, in saved games and on the way to the table, but not when it is drawn again.
    static uint8_t data[SAVE_MAX_SIZE];
    static Table copy;
    const Pack pack = {.hash = {1, 2, 3}, .cardCount = 100};
    SaveView view = {0};
    TableCard *held = &s_table.cards[tableCardAt(&s_table, (TablePlace){.kind = IN_HAND})];
    CHECK(held->faceUp);
    held->faceUp = false;
    moved = tableMove(&s_table, (TablePlace){.kind = IN_HAND}, s_end);
    CHECK(moved.position == 2 && !held->faceUp);
    size_t length = saveEncode(&s_table, &view, &pack, data);
    tableClear(&copy, &s_layout, 1);
    CHECK(saveDecode(&copy, &view, &pack, data, length));
    const TableCard *loaded = &copy.cards[tableCardAt(&copy, moved)];
    CHECK(loaded->card == held->card && !loaded->faceUp);
    moved = tableMove(&s_table, moved, (TablePlace){.kind = ON_TABLE, .x = 5});
    CHECK(!tableFaceUp(&s_table, moved));
    tableMove(&s_table, moved, s_end);
    CHECK(held->faceUp);
    checkTable(&s_table);
}

static void testStacks(void)
{
    static const uint32_t list[] = {1, 2, 3, 4, 5};
    tableClear(&s_table, &s_layout, 1);
    tableAddCards(&s_table, list, 1, true, 0, 0);
    tableAddCards(&s_table, list, 5, false, 5, 0);
    tableSetName(&s_table, 1, "Deck");
    CHECK(tableDeck(&s_table) == 1 && strcmp(tableName(&s_table, 1), "Deck") == 0 && !*tableName(&s_table, 0));

    // Cards can be moved within a stack, and put anywhere in it.
    TablePlace place = tableMove(&s_table, (TablePlace){.index = 1}, (TablePlace){.index = 1, .position = 3});
    CHECK(place.position == 2 && topCard(1) == 2 && cardAt(place) == 1 && s_table.stacks[1].count == 5);
    place = tableMove(&s_table, place, (TablePlace){.index = 1, .position = -1});
    CHECK(place.position == 4 && cardAt(place) == 1);
    place = tableMove(&s_table, (TablePlace){.index = 0}, (TablePlace){.index = 1, .position = 1});
    CHECK(place.index == 0 && place.position == 1 && s_table.stackCount == 1 && s_table.stacks[0].count == 6);
    CHECK(topCard(0) == 2 && cardAt(place) == 1 && !tableFaceUp(&s_table, place));
    CHECK(strcmp(tableName(&s_table, 0), "Deck") == 0);
    checkTable(&s_table);

    // A stack that is put on another takes along what it is.
    tableAddCards(&s_table, list, 2, true, 9, 0);
    s_table.deck = s_table.stacks[0].id;
    CHECK(tableStackOn(&s_table, 0, 1) == 0 && tableDeck(&s_table) == 0 && s_table.deck == s_table.stacks[0].id);
    CHECK(strcmp(tableName(&s_table, 0), "Deck") == 0 && s_table.stacks[0].count == 8 && topCard(0) == 2);

    // Only stacks take cards if the player wants it so.
    s_table.layout.keepSingle = true;
    tableMove(&s_table, (TablePlace){.index = 0}, (TablePlace){.kind = ON_TABLE, .x = 0});
    tableMove(&s_table, (TablePlace){.index = 0}, (TablePlace){.kind = ON_TABLE, .x = 0});
    CHECK(tableDropTarget(&s_table, 2).kind == ON_TABLE);
    s_table.stacks[2].x = 9;
    CHECK(tableDropTarget(&s_table, 2).kind == ON_STACK);

    // Deleting
    tableDelete(&s_table, (TablePlace){.index = 0, .position = 3});
    checkTable(&s_table);
    CHECK(s_table.cardCount == 7);
    CHECK(tableAddHand(&s_table) && s_table.handCount == 2 && !tableAddHand(&s_table));
    CHECK(tableDeal(&s_table, 0, 1, 3) == 3 && s_table.hands[1].count == 3);
    s_table.currentHand = 1;
    CHECK(tableDeal(&s_table, 0, 0, 100) == 2 && s_table.stackCount == 2);
    tableRemoveHand(&s_table, 1);
    checkTable(&s_table);
    CHECK(s_table.handCount == 1 && s_table.currentHand == 0 && s_table.cardCount == 4);
    tableDeleteStack(&s_table, 0);
    tableDeleteStack(&s_table, 0);
    checkTable(&s_table);
    CHECK(s_table.stackCount == 0 && s_table.cardCount == 2);

    // There are only so many names.
    char last[8];
    snprintf(last, sizeof last, "%d", TABLE_NAMES - 1);
    tableClear(&s_table, &s_layout, 1);
    for (int i = 0; i < TABLE_NAMES + 2; i++) {
        char name[8];
        snprintf(name, sizeof name, "%d", i);
        tableSetName(&s_table, tableAddCards(&s_table, list, 1, true, i, 0), name);
    }
    CHECK(strcmp(tableName(&s_table, TABLE_NAMES - 1), last) == 0 && !*tableName(&s_table, TABLE_NAMES));
    tableDeleteStack(&s_table, 0);
    tableSetName(&s_table, TABLE_NAMES, "new");
    CHECK(strcmp(tableName(&s_table, TABLE_NAMES), "new") == 0 && strcmp(tableName(&s_table, 0), "1") == 0);
}

static void testZones(void)
{
    static const uint32_t list[] = {1, 2, 3, 4, 5};
    const TablePlace row = {.kind = IN_ZONE, .index = 0, .position = -1};
    tableClear(&s_table, &s_zoned, 1);
    tableAddCards(&s_table, list, 5, false, 0, 0);
    s_table.stacks[0].y = -12;
    CHECK(tableDropTarget(&s_table, 0).kind == ON_TABLE); // only single cards go into zones
    s_table.stacks[0].y = 0;
    for (int i = 0; i < 3; i++) {
        TablePlace now = tableMove(&s_table, (TablePlace){.index = 0}, row);
        CHECK(now.index == i + 1 && s_table.stacks[now.index].zone == 0);
        CHECK(s_table.stacks[now.index].faceUp);
    }
    CHECK(tableZoneCards(&s_table, 0) == 3);
    CHECK(fabsf(s_table.stacks[2].x) < 0.01f && s_table.stacks[1].x < -3 && s_table.stacks[3].x > 3);
    CHECK(fabsf(s_table.stacks[1].x + s_table.stacks[3].x) < 0.01f && s_table.stacks[1].y == -12);

    // A card goes where it is dropped, here between the first two. Cards in zones do not become stacks.
    int card = tableSplitTop(&s_table, 0);
    s_table.stacks[card].x = s_table.stacks[2].x - 0.5f;
    s_table.stacks[card].y = -11;
    card = tableDrop(&s_table, card);
    CHECK(card == 2 && topCard(1) == 1 && topCard(2) == 4 && topCard(3) == 2 && s_table.stackCount == 5);

    // Moving within the zone: the first behind the third.
    TablePlace now = tableMove(&s_table, (TablePlace){.index = 1}, (TablePlace){.kind = IN_ZONE, .position = 3});
    CHECK(topCard(now.index) == 1 && topCard(1) == 4 && topCard(2) == 2 && topCard(3) == 1);
    now = tableMove(&s_table, now, (TablePlace){.kind = IN_ZONE, .position = 0});
    CHECK(topCard(1) == 1 && topCard(2) == 4);

    // Out of the zone again
    card = tableRaise(&s_table, 1);
    CHECK(s_table.stacks[card].zone == -1 && tableZoneCards(&s_table, 0) == 3);
    s_table.stacks[card].x = 15;
    s_table.stacks[card].y = 4;
    card = tableDrop(&s_table, card);
    CHECK(s_table.stacks[card].zone == 1 && s_table.stacks[card].rotation == 270); // that of the zone and its cards
    CHECK(fabsf(s_table.stacks[card].y - 4.25f) < 0.01f); // the top of a zone that is upside down
    checkTable(&s_table);

    // Many cards still fit.
    uint32_t many[30] = {0};
    card = tableAddCards(&s_table, many, 30, true, 0, 0);
    for (int i = 0; i < 30; i++)
        tableMove(&s_table, (TablePlace){.index = tableFind(&s_table, s_table.stacks[card].id)}, row);
    for (int i = 0; i < s_table.stackCount; i++)
        CHECK(s_table.stacks[i].zone != 0 || fabsf(s_table.stacks[i].x) <= 10 - 1.25f + 0.01f);
    checkTable(&s_table);
    CHECK(tableZoneAt(&s_table, -15, 1, 1 << ZONE_DICE) == 2 && tableZoneAt(&s_table, -15, 1, 1 << ZONE_ROW) == -1);
}

static void testSpace(void)
{
    static const uint32_t list[] = {1};
    float x, y;
    tableClear(&s_table, &s_layout, 1);
    int found = 0;
    while (tableFindSpace(&s_table, -6, -5, 6, 5, &x, &y)) {
        CHECK(fmodf(x, 0.5f) == 0 && x >= -4.75f && x <= 4.75f && y >= -3.25f && y <= 3.25f);
        CHECK(tableStackAt(&s_table, x, y) == -1);
        tableAddCards(&s_table, list, 1, true, x, y);
        found++;
    }
    CHECK(found == 8);
    s_table.layout.gridX = s_table.layout.gridY = 0;
    CHECK(tableFindSpace(&s_table, -18, -18, 18, 18, &x, &y));
    int card = tableAddCards(&s_table, list, 1, true, 10.123f, 7);
    CHECK(s_table.stacks[tableDrop(&s_table, card)].x == 10.123f); // no grid
}

// Each card should come out on top about equally often.
static void testShuffle(void)
{
    static const uint32_t cards[52];
    int top[52] = {0};
    tableClear(&s_table, &s_layout, 7);
    CHECK(tableAddCards(&s_table, cards, 52, false, 0, 0) == 0);
    for (int i = 0; i < 52000; i++) {
        tableShuffle(&s_table, 0);
        top[s_table.stacks[0].top]++;
    }
    for (int i = 0; i < 52; i++)
        CHECK(top[i] > 800 && top[i] < 1200);
    checkTable(&s_table);
}

static void testItems(void)
{
    tableClear(&s_table, &s_zoned, 3);
    int seen[7] = {0};
    CHECK(tableAddItem(&s_table, 6, 6, TABLE_RED, 0, 0) == 0);
    for (int i = 0; i < 6000; i++) {
        tableRoll(&s_table, 0);
        CHECK(s_table.items[0].value >= 1 && s_table.items[0].value <= 6);
        seen[s_table.items[0].value]++;
    }
    for (int i = 1; i <= 6; i++)
        CHECK(seen[i] > 850 && seen[i] < 1150);
    CHECK(tableAddItem(&s_table, 0, 20, TABLE_BLUE, 100, -100) == 1);
    CHECK(s_table.items[1].x == 18 && s_table.items[1].y == -18);
    tableSetValue(&s_table, 1, 100000);
    CHECK(s_table.items[1].value == TABLE_MAX_COUNTER);
    tableSetValue(&s_table, 0, 9);
    CHECK(s_table.items[0].value == 6);
    tableSetSides(&s_table, 0, 4);
    CHECK(s_table.items[0].value == 4 && s_table.items[0].sides == 4);
    tableSetSides(&s_table, 0, 0);
    CHECK(s_table.items[0].sides == 1);
    tableRemoveItem(&s_table, 0);
    CHECK(s_table.itemCount == 1 && s_table.items[0].value == TABLE_MAX_COUNTER);

    // Counters add up, but dice and empty counters do not.
    tableSetValue(&s_table, 0, 3);
    tableMoveItem(&s_table, 0, 5, 5);
    tableAddItem(&s_table, 6, 3, 0, 5, 5);
    tableAddItem(&s_table, 0, 0, 0, 5, 5);
    CHECK(tableMergeCounter(&s_table, 2) == 2 && tableMergeCounter(&s_table, 0) == 0 && s_table.itemCount == 3);
    tableAddItem(&s_table, 0, 4, 0, 5.2f, 5);
    CHECK(tableMergeCounter(&s_table, 3) == 2 && s_table.itemCount == 3 && s_table.items[2].value == 7);

    // The dice of a zone
    int count;
    CHECK(tableSum(&s_table, 2, &count) == 0 && count == 0);
    tableAddItem(&s_table, 6, 5, 0, -15, 1);
    tableAddItem(&s_table, 6, 2, 0, -16, 1);
    tableAddItem(&s_table, 0, 2, 0, -16, 1);
    CHECK(tableSum(&s_table, 2, &count) == 7 && count == 2);

    while (s_table.itemCount < TABLE_MAX_ITEMS)
        tableAddItem(&s_table, 20, 1, 0, 0, 0);
    CHECK(tableAddItem(&s_table, 6, 1, 0, 0, 0) == -1);
}

static uint32_t fnv(const uint8_t *data, size_t length)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

static void sign(uint8_t *data, size_t length)
{
    uint32_t sum = fnv(data + 12, length - 12);
    for (int b = 0; b < 4; b++)
        data[8 + b] = sum >> (8 * b);
}

// Saves and restores the current table, then tries damaged copies of the saved data.
static void testSave(const Pack *pack)
{
    static Table copy;
    static uint8_t data[SAVE_MAX_SIZE], again[SAVE_MAX_SIZE], bad[SAVE_MAX_SIZE];
    SaveView view = {1.5f, -2, 0.75f, 90}, restored;
    tableAddItem(&s_table, 6, 3, TABLE_GREEN, 1, 2);
    tableAddItem(&s_table, 0, -7, TABLE_WHITE, 3, 4);
    tableRotateItem(&s_table, s_table.itemCount - 1, -300);
    tableRotateItem(&s_table, s_table.itemCount - 1, -100);
    s_table.points = -12;
    s_table.boards = 0x80000001u;
    s_table.decksLoaded = 2;
    s_table.deck = s_table.stackCount > 0 ? s_table.stacks[s_table.stackCount - 1].id : 0;
    if (s_table.stackCount > 0)
        tableSetName(&s_table, 0, "Élan");
    size_t length = saveEncode(&s_table, &view, pack, data);
    CHECK(length <= SAVE_MAX_SIZE);

    remove("table_test.tmp");
    CHECK(!saveExists("table_test.tmp"));
    CHECK(saveWrite("table_test.tmp", data, length) && saveWrite("table_test.tmp", data, length));
    tableClear(&copy, &s_zoned, 0);
    CHECK(saveRead("table_test.tmp", &copy, &restored, pack, again));
    checkTable(&copy);
    CHECK(restored.viewX == 1.5f && restored.viewY == -2 && restored.zoom == 0.75f && restored.angle == 90);
    CHECK(copy.points == -12 && copy.items[copy.itemCount - 2].color == TABLE_GREEN);
    CHECK(copy.items[copy.itemCount - 2].rotation == 0 && copy.items[copy.itemCount - 1].rotation == -40);
    if (copy.stackCount > 0)
        CHECK(tableDeck(&copy) == copy.stackCount - 1 && strcmp(tableName(&copy, 0), "Élan") == 0);
    CHECK(saveEncode(&copy, &restored, pack, again) == length && memcmp(data, again, length) == 0);

    // Version 2 had no rotations of dice and counters.
    size_t names = 2, old = length;
    for (int i = 0; i < TABLE_NAMES; i++)
        names += 1 + strlen(s_table.names[i]);
    memcpy(bad, data, length);
    for (int i = s_table.itemCount - 1; i >= 0; i--) {
        uint8_t *rotation = bad + length - names - (s_table.itemCount - i) * 17 + 8;
        memmove(rotation, rotation + 4, bad + old - rotation - 4);
        old -= 4;
    }
    bad[4] = 2;
    sign(bad, old);
    tableClear(&copy, &s_zoned, 0);
    CHECK(saveDecode(&copy, &restored, pack, bad, old) && copy.itemCount == s_table.itemCount);
    for (int i = 0; i < copy.itemCount; i++)
        CHECK(copy.items[i].rotation == 0 && copy.items[i].x == s_table.items[i].x && copy.items[i].value == s_table.items[i].value);

    // As if the power went out just before the new file was renamed.
    CHECK(rename("table_test.tmp", "table_test.tmp.new") == 0);
    tableClear(&copy, &s_zoned, 0);
    CHECK(saveRead("table_test.tmp", &copy, &restored, pack, again));
    saveDelete("table_test.tmp");
    tableClear(&copy, &s_zoned, 0);
    CHECK(!saveRead("table_test.tmp", &copy, &restored, pack, again));

    Pack other = *pack;
    other.hash[5] ^= 1;
    tableClear(&copy, &s_zoned, 0);
    CHECK(!saveDecode(&copy, &restored, &other, data, length));

    for (int i = 0; i < 20000; i++) {
        memcpy(bad, data, length);
        size_t cut = i % 10 ? length : rand() % length;
        for (int n = rand() % 3; n >= 0; n--)
            bad[12 + rand() % (length - 12)] = rand() % 3 ? rand() : 0xFF;
        // Usually with a correct checksum, to get to the checks behind it.
        if (cut > 12 && i % 4)
            sign(bad, cut);
        if (i % 7 == 0)
            bad[4] = 1 + rand() % 2; // read it as an old version
        tableClear(&copy, &s_zoned, 0);
        if (saveDecode(&copy, &restored, pack, bad, cut))
            checkTable(&copy);
    }
}

static void add(uint8_t **at, const void *value, size_t size)
{
    memcpy(*at, value, size);
    *at += size;
}

// Games saved by version 0.3 and before: a stack of two at (3, -4), a card in the hand, and a counter at 20.
static void testOldSave(void)
{
    static uint8_t data[512];
    static Table copy;
    const Pack pack = {.hash = {1, 2, 3}, .cardCount = 5};
    const uint32_t start[] = {1, 0}, deck = PACK_NONE, seed[] = {9, 0};
    const float view[] = {2, 3}, place[] = {3, -4, 90}, item[] = {1, 1};
    const int16_t counts[] = {3, 1, 1, 1}, below[] = {1, -1, -1}, stack[] = {0, 2}, hand = 2, values[] = {0, 20};
    uint8_t *at = data;
    add(&at, "CGSS", 4);
    add(&at, start, 8);
    add(&at, pack.hash, 32);
    add(&at, &deck, 4);
    add(&at, view, 8);
    add(&at, seed, 8);
    add(&at, counts, 8);
    for (uint32_t i = 0; i < 3; i++) {
        uint32_t card = i + 2;
        uint8_t faceUp = i == 2;
        add(&at, &card, 4);
        add(&at, &below[i], 2);
        add(&at, &faceUp, 1);
    }
    add(&at, place, 12);
    add(&at, stack, 4);
    add(&at, &hand, 2);
    add(&at, item, 8);
    add(&at, values, 4);
    sign(data, at - data);

    SaveView restored;
    tableClear(&copy, &s_zoned, 0);
    CHECK(saveDecode(&copy, &restored, &pack, data, at - data));
    checkTable(&copy);
    CHECK(restored.viewX == 2 && restored.zoom == 0 && restored.angle == 0);
    CHECK(copy.stackCount == 1 && copy.stacks[0].count == 2 && copy.stacks[0].y == -4 && copy.stacks[0].zone == -1);
    CHECK(copy.handCount == 1 && copy.hands[0].count == 1 && copy.cards[copy.hands[0].cards[0]].card == 4);
    CHECK(copy.items[0].value == 20 && copy.items[0].color == TABLE_BLUE && tableDeck(&copy) == 0);
}

// Tables could have six hands before. The second hand gets the cards of the others.
static void testManyHands(void)
{
    static uint8_t data[SAVE_MAX_SIZE], more[SAVE_MAX_SIZE];
    static Table copy;
    const Pack pack = {.hash = {1, 2, 3}, .cardCount = 5};
    const uint32_t cards[] = {0, 1, 2, 3, 4};
    SaveView view = {0};
    tableClear(&s_table, &s_zoned, 1);
    tableAddCards(&s_table, cards, 5, false, 0, 0);
    tableAddHand(&s_table);
    tableDeal(&s_table, 0, 1, 4);
    size_t length = saveEncode(&s_table, &view, &pack, data);
    // After the numbers: 5 cards, 1 stack, no cards in the first hand, and 4 in the second. Make it three hands of
    // 1, 1 and 2 cards.
    const size_t numbers = 12 + 32 + 16 + 8 + 8 + 2 + 6, second = numbers + 6 + 5 * 7 + 18 + 2;
    CHECK(data[numbers] == 2 && data[second] == 4);
    const uint8_t split[] = {1, 0, data[second + 2], data[second + 3], 1, 0, data[second + 4], data[second + 5], 2, 0};
    memcpy(more, data, second);
    memcpy(more + second, split, sizeof split);
    memcpy(more + second + sizeof split, data + second + 6, length - second - 6);
    more[numbers] = 4;
    more[numbers + 2] = 3; // the current one
    sign(more, length + 4);
    tableClear(&copy, &s_zoned, 0);
    CHECK(saveDecode(&copy, &view, &pack, more, length + 4));
    checkTable(&copy);
    CHECK(copy.handCount == 2 && copy.currentHand == 1 && copy.hands[0].count == 0 && copy.hands[1].count == 4);
    CHECK(memcmp(copy.hands[1].cards, s_table.hands[1].cards, 4 * sizeof *copy.hands[1].cards) == 0);
}

static TablePlace anyCard(void)
{
    int hand = rand() % s_table.handCount;
    if (s_table.hands[hand].count > 0 && (rand() % 3 == 0 || s_table.stackCount == 0))
        return (TablePlace){.kind = IN_HAND, .index = hand, .position = rand() % s_table.hands[hand].count};
    int stack = s_table.stackCount > 0 ? rand() % s_table.stackCount : -1;
    return (TablePlace){.index = stack, .position = stack < 0 ? 0 : rand() % s_table.stacks[stack].count};
}

static void moveAtRandom(float x, float y)
{
    TablePlace from = anyCard(), to = {.x = x, .y = y};
    if (from.index < 0)
        return;
    uint32_t card = cardAt(from);
    switch (rand() % 4) {
    case 0:
        if (s_table.stackCount == 0)
            return;
        to.index = rand() % s_table.stackCount;
        if (s_table.stacks[to.index].zone >= 0)
            return;
        to.position = rand() % (s_table.stacks[to.index].count + 1);
        break;
    case 1:
        to.kind = IN_HAND;
        to.index = rand() % s_table.handCount;
        to.position = rand() % (s_table.hands[to.index].count + 2) - 1;
        break;
    case 2:
        to.kind = IN_ZONE;
        to.index = rand() % 2;
        to.position = rand() % 6 - 1;
        break;
    default: to.kind = ON_TABLE;
    }
    TablePlace now = tableMove(&s_table, from, to);
    CHECK(cardAt(now) == card);
    CHECK(to.kind != IN_ZONE || s_table.stacks[now.index].zone == to.index);
    if (to.kind == ON_TABLE)
        tableDrop(&s_table, now.index);
}

static void playAtRandom(const Pack *pack)
{
    static uint32_t cards[TABLE_MAX_CARDS];
    for (int round = 0; round < 3; round++) {
        int count = 0;
        for (; count < 60 + round * 40; count++)
            cards[count] = rand() % pack->cardCount;
        tableClear(&s_table, &s_zoned, round);
        CHECK(tableAddCards(&s_table, cards, count, false, 0, 0) == 0);
        for (int i = 0; i < 20000 && s_table.cardCount > 0; i++) {
            float x = rand() % 40 - 20, y = rand() % 40 - 20;
            int stack = s_table.stackCount > 0 ? rand() % s_table.stackCount : -1, hand = rand() % s_table.handCount;
            int action = rand() % 12;
            if (stack < 0 && action < 9)
                action = 9;
            switch (action) {
            case 0: tableShuffle(&s_table, stack); break;
            case 1:
            case 2: tableFlip(&s_table, (TablePlace){.index = stack}); break;
            case 3: tableRotate(&s_table, stack, 90); break;
            case 4: tableDeal(&s_table, stack, hand, rand() % 3); break;
            case 5:
                if (rand() % 50 == 0)
                    tableMoveAll(&s_table, stack, hand, rand() % (s_table.hands[hand].count + 1));
                break;
            case 6:
            case 7:
                stack = rand() % 2 ? tableRaise(&s_table, stack) : tableSplitTop(&s_table, stack);
                CHECK(stack == s_table.stackCount - 1);
                s_table.stacks[stack].x = x;
                s_table.stacks[stack].y = y;
                stack = tableDrop(&s_table, stack);
                CHECK(stack >= 0 && stack < s_table.stackCount);
                break;
            case 8:
                if (rand() % 100 == 0)
                    tableDelete(&s_table, anyCard());
                break;
            case 9:
                if (rand() % 100 == 0 && s_table.handCount > 1 && s_table.hands[hand].count < 3)
                    tableRemoveHand(&s_table, hand);
                else if (rand() % 100 == 0)
                    tableAddHand(&s_table);
                break;
            default: moveAtRandom(x, y);
            }
            checkTable(&s_table);
        }
        testSave(pack);
        printf("round %d: %d cards, ok\n", round, s_table.cardCount);
    }
}

int main(int argc, char **argv)
{
    testRules();
    testStacks();
    testZones();
    testSpace();
    testShuffle();
    testItems();
    testOldSave();
    testManyHands();
    for (int i = 1; i < argc; i++) {
        Pack pack;
        const char *error = packOpen(&pack, argv[i]);
        if (error) {
            fprintf(stderr, "%s: %s\n", argv[i], error);
            return 1;
        }
        playAtRandom(&pack);
        packClose(&pack);
    }
    puts("table: ok");
    return 0;
}
