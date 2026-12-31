// SPDX-License-Identifier: MIT

#include "table.h"

#include <math.h>
#include <string.h>

#define RADIANS (3.14159265f / 180)

void tableClear(Table *table, const TableLayout *layout, uint64_t seed)
{
    memset(table, 0, sizeof *table);
    table->layout = *layout;
    table->random = seed;
}

// --- Random numbers (SplitMix64) ---

static uint32_t randomBelow(Table *table, uint32_t limit)
{
    uint32_t unbiased = UINT32_MAX - UINT32_MAX % limit, value;
    do {
        uint64_t z = table->random += 0x9E3779B97F4A7C15u;
        z = (z ^ z >> 30) * 0xBF58476D1CE4E5B9u;
        z = (z ^ z >> 27) * 0x94D049BB133111EBu;
        value = (z ^ z >> 31) >> 32;
    } while (value >= unbiased);
    return value % limit;
}

// --- Stacks ---

static int addStack(Table *table, float x, float y, float rotation, int top, int count)
{
    table->stacks[table->stackCount] =
        (TableStack){.x = x, .y = y, .rotation = rotation, .top = top, .count = count};
    return table->stackCount++;
}

static void removeStack(Table *table, int stack)
{
    table->stackCount--;
    memmove(&table->stacks[stack], &table->stacks[stack + 1],
            (table->stackCount - stack) * sizeof *table->stacks);
}

static int popCard(Table *table, int stack)
{
    TableStack *s = &table->stacks[stack];
    int card = s->top;
    s->top = table->cards[card].below;
    s->count--;
    table->cards[card].below = -1;
    return card;
}

int tableDeckSize(const Pack *pack, uint32_t deck)
{
    const PackDeck *d = &pack->decks[deck];
    uint32_t total = 0;
    for (uint32_t i = 0; i < d->count; i++) {
        uint32_t copies = pack->deckCards[d->first + i].count;
        if (copies > TABLE_MAX_CARDS - total)
            return 0;
        total += copies;
    }
    return total;
}

int tableAddDeck(Table *table, const Pack *pack, uint32_t deck, float x, float y)
{
    const PackDeck *d = &pack->decks[deck];
    int total = tableDeckSize(pack, deck);
    if (total == 0 || total > TABLE_MAX_CARDS - table->cardCount)
        return -1;

    // The first card of the deck goes on top.
    int first = table->cardCount;
    for (uint32_t i = 0; i < d->count; i++)
        for (uint32_t n = 0; n < pack->deckCards[d->first + i].count; n++) {
            table->cards[table->cardCount] =
                (TableCard){.card = pack->deckCards[d->first + i].card, .below = table->cardCount + 1};
            table->cardCount++;
        }
    table->cards[table->cardCount - 1].below = -1;
    return addStack(table, x, y, 0, first, total);
}

int tableAddCards(Table *table, const uint32_t *cards, int count, float x, float y)
{
    if (count <= 0 || count > TABLE_MAX_CARDS - table->cardCount)
        return -1;
    int first = table->cardCount;
    for (int i = 0; i < count; i++, table->cardCount++)
        table->cards[table->cardCount] = (TableCard){.card = cards[i], .below = table->cardCount + 1};
    table->cards[table->cardCount - 1].below = -1;
    return addStack(table, x, y, 0, first, count);
}

void tableShuffle(Table *table, int stack)
{
    TableStack *s = &table->stacks[stack];
    int16_t order[TABLE_MAX_CARDS] = {0};
    int count = 0;
    if (s->count < 2)
        return;
    for (int card = s->top; card >= 0; card = table->cards[card].below)
        order[count++] = card;
    for (int i = count - 1; i > 0; i--) {
        int j = randomBelow(table, i + 1);
        int16_t swap = order[i];
        order[i] = order[j];
        order[j] = swap;
    }
    s->top = order[0];
    for (int i = 0; i < count; i++)
        table->cards[order[i]].below = i + 1 < count ? order[i + 1] : -1;
}

void tableFlipTop(Table *table, int stack)
{
    TableCard *card = &table->cards[table->stacks[stack].top];
    card->faceUp = !card->faceUp;
}

void tableTurnOver(Table *table, int stack)
{
    int above = -1, card = table->stacks[stack].top;
    while (card >= 0) {
        int below = table->cards[card].below;
        table->cards[card].below = above;
        table->cards[card].faceUp = !table->cards[card].faceUp;
        above = card;
        card = below;
    }
    table->stacks[stack].top = above;
}

void tableRotate(Table *table, int stack, float degrees)
{
    table->stacks[stack].rotation = fmodf(table->stacks[stack].rotation + degrees, 360);
}

int tableRaise(Table *table, int stack)
{
    TableStack raised = table->stacks[stack];
    removeStack(table, stack);
    table->stacks[table->stackCount] = raised;
    return table->stackCount++;
}

int tableSplitTop(Table *table, int stack)
{
    TableStack *s = &table->stacks[stack];
    if (s->count == 1)
        return tableRaise(table, stack);
    float x = s->x, y = s->y, rotation = s->rotation;
    return addStack(table, x, y, rotation, popCard(table, stack), 1);
}

// --- Moving ---

// A point relative to a stack's center, as if the stack were not rotated.
static void toLocal(const TableStack *stack, float x, float y, float *localX, float *localY)
{
    float sine = sinf(stack->rotation * RADIANS), cosine = cosf(stack->rotation * RADIANS);
    float dx = x - stack->x, dy = y - stack->y;
    *localX = dx * cosine + dy * sine;
    *localY = dy * cosine - dx * sine;
}

static float place(float position, float grid, float matSize)
{
    float limit = matSize / 2;
    if (grid > 0) {
        position = roundf(position / grid) * grid;
        limit = floorf(limit / grid) * grid;
    }
    return fmaxf(-limit, fminf(limit, position));
}

int tableDropTarget(const Table *table, int stack)
{
    const TableLayout *layout = &table->layout;
    float x = place(table->stacks[stack].x, layout->gridX, layout->matWidth);
    float y = place(table->stacks[stack].y, layout->gridY, layout->matHeight);
    for (int i = table->stackCount - 1; i >= 0; i--) {
        if (i == stack)
            continue;
        // Close enough to be meant as "on top", but not so far that fanned-out cards join up.
        float localX, localY;
        toLocal(&table->stacks[i], x, y, &localX, &localY);
        if (fabsf(localX) < layout->cardWidth * 0.35f && fabsf(localY) < layout->cardHeight * 0.2f)
            return i;
    }
    return -1;
}

int tableDrop(Table *table, int stack)
{
    TableStack *s = &table->stacks[stack];
    int target = tableDropTarget(table, stack);
    if (target < 0) {
        s->x = place(s->x, table->layout.gridX, table->layout.matWidth);
        s->y = place(s->y, table->layout.gridY, table->layout.matHeight);
        return stack;
    }
    int bottom = s->top;
    while (table->cards[bottom].below >= 0)
        bottom = table->cards[bottom].below;
    table->cards[bottom].below = table->stacks[target].top;
    table->stacks[target].top = s->top;
    table->stacks[target].count += s->count;
    removeStack(table, stack);
    return target > stack ? target - 1 : target;
}

int tableStackAt(const Table *table, float x, float y)
{
    for (int i = table->stackCount - 1; i >= 0; i--) {
        float localX, localY;
        toLocal(&table->stacks[i], x, y, &localX, &localY);
        if (fabsf(localX) <= table->layout.cardWidth / 2 && fabsf(localY) <= table->layout.cardHeight / 2)
            return i;
    }
    return -1;
}

// --- Hand ---

void tableDraw(Table *table, int stack, int index)
{
    int card = popCard(table, stack);
    if (table->stacks[stack].count == 0)
        removeStack(table, stack);
    if (index < 0)
        index = 0;
    if (index > table->handCount)
        index = table->handCount;
    memmove(&table->hand[index + 1], &table->hand[index], (table->handCount - index) * sizeof *table->hand);
    table->hand[index] = card;
    table->cards[card].faceUp = true;
    table->handCount++;
}

void tableTakeAll(Table *table, int stack, int index)
{
    for (int count = table->stacks[stack].count; count > 0; count--)
        tableDraw(table, stack, index);
}

int tablePlay(Table *table, int index, bool faceUp, float x, float y)
{
    int card = table->hand[index];
    table->handCount--;
    memmove(&table->hand[index], &table->hand[index + 1], (table->handCount - index) * sizeof *table->hand);
    table->cards[card].faceUp = faceUp;
    return addStack(table, x, y, 0, card, 1);
}

// --- Dice and counters ---

int tableAddItem(Table *table, int sides, int value, float x, float y)
{
    if (table->itemCount == TABLE_MAX_ITEMS)
        return -1;
    table->items[table->itemCount] = (TableItem){.sides = sides, .value = value};
    tableMoveItem(table, table->itemCount, x, y);
    return table->itemCount++;
}

void tableRemoveItem(Table *table, int item)
{
    table->itemCount--;
    memmove(&table->items[item], &table->items[item + 1], (table->itemCount - item) * sizeof *table->items);
}

void tableMoveItem(Table *table, int item, float x, float y)
{
    table->items[item].x = place(x, 0, table->layout.matWidth);
    table->items[item].y = place(y, 0, table->layout.matHeight);
}

void tableRoll(Table *table, int item)
{
    table->items[item].value = randomBelow(table, table->items[item].sides) + 1;
}

void tableSetSides(Table *table, int item, int sides)
{
    table->items[item].sides = sides;
    table->items[item].value = sides;
}

void tableCount(Table *table, int item, int change)
{
    int value = table->items[item].value + change;
    if (value < TABLE_MIN_COUNTER)
        value = TABLE_MIN_COUNTER;
    if (value > TABLE_MAX_COUNTER)
        value = TABLE_MAX_COUNTER;
    table->items[item].value = value;
}
