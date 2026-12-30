// SPDX-License-Identifier: MIT
//
// Tests table.c on a PC with real packs:
//   cc -std=c11 -Wall -Wextra -fsanitize=address,undefined -o table_test
//       app/tests/table_test.c app/source/table.c app/source/pack.c -lm
//   ./table_test packs/*.cgspack
// Without packs it uses only made-up decks.

#include "../source/table.h"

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

static void playAtRandom(const Pack *pack)
{
    for (uint32_t deck = 0; deck < pack->deckCount; deck++) {
        tableClear(&s_table, &s_layout, deck);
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
        printf("%s: %d cards, ok\n", packString(pack, pack->decks[deck].name), s_table.cardCount);
    }
}

int main(int argc, char **argv)
{
    testRules();
    testShuffle();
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
