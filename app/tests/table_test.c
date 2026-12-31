// SPDX-License-Identifier: MIT
//
// Tests table.c and save.c on a PC with real packs:
//   cc -std=c11 -Wall -Wextra -o table_test app/tests/table_test.c app/source/{table,save,pack}.c -lm
//   ./table_test packs/*.cgspack
// Without packs it uses only made-up decks.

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
static const TableLayout s_layout = {2.5f, 3.5f, 36, 36, 0.5f, 0.5f};

// Every card must be in exactly one place.
static void checkTable(const Table *table)
{
    static int seen[TABLE_MAX_CARDS];
    memset(seen, 0, sizeof seen);
    int total = table->handCount;
    for (int i = 0; i < table->handCount; i++) {
        seen[table->hand[i]]++;
        CHECK(table->cards[table->hand[i]].faceUp);
    }
    for (int i = 0; i < table->stackCount; i++) {
        int count = 0;
        for (int card = table->stacks[i].top; card >= 0; card = table->cards[card].below) {
            seen[card]++;
            CHECK(++count <= table->cardCount);
        }
        CHECK(count > 0 && count == table->stacks[i].count);
        total += count;
    }
    CHECK(total == table->cardCount);
    for (int i = 0; i < table->cardCount; i++)
        CHECK(seen[i] == 1);
}

static uint32_t topCard(int stack)
{
    return s_table.cards[s_table.stacks[stack].top].card;
}

static void testRules(void)
{
    static const PackDeck decks[] = {{0, 0, 3}, {0, 3, 1}, {0, 4, 2}, {0, 6, 0}};
    static const PackDeckCard cards[] = {{10, 1}, {11, 2}, {12, 1}, {13, TABLE_MAX_CARDS}, {1, UINT32_MAX}, {2, 5}};
    const Pack pack = {.decks = decks, .deckCards = cards, .deckCount = 4, .deckCardCount = 6};

    tableClear(&s_table, &s_layout, 1);
    int deck = tableAddDeck(&s_table, &pack, 0, -8, -4);
    CHECK(deck == 0 && s_table.cardCount == 4 && topCard(0) == 10);
    const uint32_t list[] = {7, 8};
    CHECK(tableAddCards(&s_table, list, 0, 5, 5) == -1 && tableAddCards(&s_table, list, TABLE_MAX_CARDS, 5, 5) == -1);
    static Table other;
    tableClear(&other, &s_layout, 1);
    CHECK(tableAddCards(&other, list, 2, 0, 0) == 0 && tableAddCards(&other, list, 1, 5, 5) == 1);
    CHECK(other.cardCount == 3 && other.stacks[0].count == 2 && other.cards[other.stacks[0].top].card == 7);
    CHECK(tableAddDeck(&s_table, &pack, 1, 0, 0) == -1); // does not fit
    CHECK(tableAddDeck(&s_table, &pack, 2, 0, 0) == -1); // nor does this, even if counts wrap
    CHECK(tableAddDeck(&s_table, &pack, 3, 0, 0) == -1); // empty
    checkTable(&s_table);

    // Turning a stack over puts the bottom card on top, face up.
    tableTurnOver(&s_table, 0);
    CHECK(topCard(0) == 12 && s_table.cards[s_table.stacks[0].top].faceUp);
    tableTurnOver(&s_table, 0);
    CHECK(topCard(0) == 10 && !s_table.cards[s_table.stacks[0].top].faceUp);

    // Taking the top card off and dropping it back.
    int card = tableSplitTop(&s_table, 0);
    CHECK(card == 1 && topCard(1) == 10 && topCard(0) == 11);
    CHECK(tableDropTarget(&s_table, 1) == 0);
    s_table.stacks[1].x += 0.6f;
    CHECK(tableDrop(&s_table, 1) == 0 && s_table.stackCount == 1 && topCard(0) == 10);

    // Fanned out down the table it stays separate, on the grid.
    card = tableSplitTop(&s_table, 0);
    s_table.stacks[card].y += 1.1f;
    CHECK(tableDrop(&s_table, card) == 1 && s_table.stacks[1].y == -3);
    CHECK(tableStackAt(&s_table, -8, -3) == 1 && tableStackAt(&s_table, -8, -5.5f) == 0);
    CHECK(tableStackAt(&s_table, -6.5f, -4) == -1);
    tableRotate(&s_table, 0, 90);
    CHECK(tableStackAt(&s_table, -6.5f, -4.5f) == 0 && tableStackAt(&s_table, -8, -5.5f) == -1);

    // Cards cannot leave the mat.
    s_table.stacks[1].x = 100;
    CHECK(s_table.stacks[tableDrop(&s_table, 1)].x == 18);

    // The hand.
    tableDraw(&s_table, 1, 0);
    CHECK(s_table.handCount == 1 && s_table.stackCount == 1);
    tableTakeAll(&s_table, 0, 99);
    CHECK(s_table.handCount == 4 && s_table.stackCount == 0);
    CHECK(tablePlay(&s_table, 0, false, 1, 1) == 0 && topCard(0) == 10 && s_table.handCount == 3);
    checkTable(&s_table);
}

// Each card should come out on top about equally often.
static void testShuffle(void)
{
    static const PackDeck deck = {0, 0, 1};
    static const PackDeckCard cards = {0, 52};
    const Pack pack = {.decks = &deck, .deckCards = &cards, .deckCount = 1, .deckCardCount = 1};
    int top[52] = {0};
    tableClear(&s_table, &s_layout, 7);
    CHECK(tableAddDeck(&s_table, &pack, 0, 0, 0) == 0);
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
    tableClear(&s_table, &s_layout, 3);
    int seen[7] = {0};
    CHECK(tableAddItem(&s_table, 6, 6, 0, 0) == 0);
    for (int i = 0; i < 6000; i++) {
        tableRoll(&s_table, 0);
        CHECK(s_table.items[0].value >= 1 && s_table.items[0].value <= 6);
        seen[s_table.items[0].value]++;
    }
    for (int i = 1; i <= 6; i++)
        CHECK(seen[i] > 850 && seen[i] < 1150);
    CHECK(tableAddItem(&s_table, 0, 20, 100, -100) == 1);
    CHECK(s_table.items[1].x == 18 && s_table.items[1].y == -18);
    tableCount(&s_table, 1, -5);
    CHECK(s_table.items[1].value == 15);
    tableCount(&s_table, 1, 100000);
    CHECK(s_table.items[1].value == TABLE_MAX_COUNTER);
    tableRemoveItem(&s_table, 0);
    CHECK(s_table.itemCount == 1 && s_table.items[0].value == TABLE_MAX_COUNTER);
    while (s_table.itemCount < TABLE_MAX_ITEMS)
        tableAddItem(&s_table, 20, 1, 0, 0);
    CHECK(tableAddItem(&s_table, 6, 1, 0, 0) == -1);
}

static uint32_t fnv(const uint8_t *data, size_t length)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

// Saves and restores the current table, then tries damaged copies of the saved data.
static void testSave(const Pack *pack)
{
    static Table copy;
    static uint8_t data[SAVE_MAX_SIZE], again[SAVE_MAX_SIZE], bad[SAVE_MAX_SIZE];
    SaveView view = {PACK_NONE, 1.5f, -2}, restored;
    tableAddItem(&s_table, 6, 3, 1, 2);
    tableAddItem(&s_table, 0, -7, 3, 4);
    size_t length = saveEncode(&s_table, &view, pack, data);
    CHECK(length <= SAVE_MAX_SIZE);

    remove("table_test.tmp");
    CHECK(!saveExists("table_test.tmp"));
    CHECK(saveWrite("table_test.tmp", data, length) && saveWrite("table_test.tmp", data, length));
    tableClear(&copy, &s_layout, 0);
    CHECK(saveRead("table_test.tmp", &copy, &restored, pack, again));
    checkTable(&copy);
    CHECK(restored.deck == PACK_NONE && restored.viewX == 1.5f && restored.viewY == -2);
    CHECK(saveEncode(&copy, &restored, pack, again) == length && memcmp(data, again, length) == 0);

    // Decks of the player are not in the pack. Other numbers have to be.
    view.deck = SAVE_PLAYER_DECK | 12345;
    tableClear(&copy, &s_layout, 0);
    CHECK(saveDecode(&copy, &restored, pack, again, saveEncode(&s_table, &view, pack, again)));
    CHECK(restored.deck == view.deck);
    view.deck = pack->deckCount;
    tableClear(&copy, &s_layout, 0);
    CHECK(!saveDecode(&copy, &restored, pack, again, saveEncode(&s_table, &view, pack, again)));

    // As if the power went out just before the new file was renamed.
    CHECK(rename("table_test.tmp", "table_test.tmp.new") == 0);
    tableClear(&copy, &s_layout, 0);
    CHECK(saveRead("table_test.tmp", &copy, &restored, pack, again));
    remove("table_test.tmp.new");

    Pack other = *pack;
    other.hash[5] ^= 1;
    tableClear(&copy, &s_layout, 0);
    CHECK(!saveDecode(&copy, &restored, &other, data, length));

    for (int i = 0; i < 20000; i++) {
        memcpy(bad, data, length);
        size_t cut = i % 10 ? length : rand() % length;
        for (int n = rand() % 3; n >= 0; n--)
            bad[12 + rand() % (length - 12)] = rand() % 3 ? rand() : 0xFF;
        // Usually with a correct checksum, to get to the checks behind it.
        if (cut > 12 && i % 4) {
            uint32_t sum = fnv(bad + 12, cut - 12);
            for (int b = 0; b < 4; b++)
                bad[8 + b] = sum >> (8 * b);
        }
        tableClear(&copy, &s_layout, 0);
        if (saveDecode(&copy, &restored, pack, bad, cut))
            checkTable(&copy);
    }
}

static void playAtRandom(const Pack *pack)
{
    for (uint32_t deck = 0; deck < pack->deckCount; deck++) {
        tableClear(&s_table, &s_layout, deck);
        if (tableDeckSize(pack, deck) == 0) {
            CHECK(tableAddDeck(&s_table, pack, deck, 0, 0) == -1);
            continue;
        }
        CHECK(tableAddDeck(&s_table, pack, deck, 0, 0) == 0);
        tableShuffle(&s_table, 0);
        for (int i = 0; i < 20000; i++) {
            float x = rand() % 40 - 20, y = rand() % 40 - 20;
            if (s_table.handCount > 0 && (rand() % 3 == 0 || s_table.stackCount == 0)) {
                tableDrop(&s_table, tablePlay(&s_table, rand() % s_table.handCount, rand() % 2, x, y));
            } else {
                int stack = rand() % s_table.stackCount;
                switch (rand() % 8) {
                case 0: tableShuffle(&s_table, stack); break;
                case 1: tableFlipTop(&s_table, stack); break;
                case 2: tableTurnOver(&s_table, stack); break;
                case 3: tableRotate(&s_table, stack, 90); break;
                case 4: tableDraw(&s_table, stack, rand() % (s_table.handCount + 1)); break;
                case 5:
                    if (rand() % 50 == 0)
                        tableTakeAll(&s_table, stack, rand() % (s_table.handCount + 1));
                    break;
                default:
                    stack = rand() % 2 ? tableRaise(&s_table, stack) : tableSplitTop(&s_table, stack);
                    CHECK(stack == s_table.stackCount - 1);
                    s_table.stacks[stack].x = x;
                    s_table.stacks[stack].y = y;
                    stack = tableDrop(&s_table, stack);
                    CHECK(stack >= 0 && stack < s_table.stackCount);
                }
            }
            checkTable(&s_table);
        }
        testSave(pack);
        printf("%s: %d cards, ok\n", packString(pack, pack->decks[deck].name), s_table.cardCount);
    }
}

int main(int argc, char **argv)
{
    testRules();
    testShuffle();
    testItems();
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
