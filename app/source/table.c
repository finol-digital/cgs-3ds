// SPDX-License-Identifier: MIT

#include "table.h"

#include "text.h"

#include <math.h>
#include <string.h>

#define RADIANS (3.14159265f / 180)
#define COLUMN_STEP 0.36f // between the cards of a full column, in heights of a card
#define COUNTER_SIZE 0.6f // inches

static int limit(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

void tableClear(Table *table, const TableLayout *layout, uint64_t seed)
{
    TableLayout copy = *layout; // it may be the table's own
    memset(table, 0, sizeof *table);
    table->layout = copy;
    table->random = seed;
    table->handCount = 1;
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

// --- Zones ---

// A point relative to a center, as if what is there were not rotated.
static void toLocal(float centerX, float centerY, float rotation, float x, float y, float *localX, float *localY)
{
    float sine = sinf(rotation * RADIANS), cosine = cosf(rotation * RADIANS);
    float dx = x - centerX, dy = y - centerY;
    *localX = dx * cosine + dy * sine;
    *localY = dy * cosine - dx * sine;
}

int tableZoneCards(const Table *table, int zone)
{
    int count = 0;
    for (int i = 0; i < table->stackCount; i++)
        count += table->stacks[i].zone == zone;
    return count;
}

// How far the nth of some cards is from the middle of a row or column.
static float zoneOffset(const TableLayout *layout, const GameZone *zone, int index, int count)
{
    bool row = zone->kind == ZONE_ROW;
    float length = row ? zone->width : zone->height, card = row ? layout->cardWidth : layout->cardHeight;
    float step = card * (row ? layout->rowStep > 0 ? layout->rowStep : 1.04f : COLUMN_STEP);
    float free = length - card - (count - 1) * step;
    if (free < 0) // squeeze them in
        return length <= card ? 0 : (card - length) / 2 + index * (length - card) / (count - 1);
    // Otherwise the cards spread out. Those of a row are in the middle of their share, others at its top.
    step += free / count;
    return (card - length) / 2 + index * step + (row ? free / count / 2 : 0);
}

void tableArrange(Table *table)
{
    for (int z = 0; z < table->layout.zoneCount; z++) {
        const GameZone *zone = &table->layout.zones[z];
        int count = tableZoneCards(table, z), index = 0;
        for (int i = 0; i < table->stackCount; i++) {
            TableStack *stack = &table->stacks[i];
            if (stack->zone != z)
                continue;
            float offset = zoneOffset(&table->layout, zone, index++, count);
            float sine = sinf(zone->rotation * RADIANS), cosine = cosf(zone->rotation * RADIANS);
            stack->x = zone->x + (zone->kind == ZONE_ROW ? offset * cosine : -offset * sine);
            stack->y = zone->y + (zone->kind == ZONE_ROW ? offset * sine : offset * cosine);
        }
    }
}

int tableZoneAt(const Table *table, float x, float y, unsigned kinds)
{
    for (int i = table->layout.zoneCount - 1; i >= 0; i--) {
        const GameZone *zone = &table->layout.zones[i];
        float localX, localY;
        toLocal(zone->x, zone->y, zone->rotation, x, y, &localX, &localY);
        if ((kinds >> zone->kind & 1) && fabsf(localX) <= zone->width / 2 && fabsf(localY) <= zone->height / 2)
            return i;
    }
    return -1;
}

// --- Stacks ---

static int addStack(Table *table, float x, float y, float rotation, int top, int count)
{
    table->stacks[table->stackCount] = (TableStack){.x = x,
                                                    .y = y,
                                                    .rotation = fmodf(rotation, 360),
                                                    .top = top,
                                                    .count = count,
                                                    .zone = -1,
                                                    .name = -1,
                                                    .id = ++table->nextId};
    return table->stackCount++;
}

static void removeStack(Table *table, int stack)
{
    bool arrange = table->stacks[stack].zone >= 0;
    table->stackCount--;
    memmove(&table->stacks[stack], &table->stacks[stack + 1],
            (table->stackCount - stack) * sizeof *table->stacks);
    if (arrange)
        tableArrange(table);
}

int tableAddCards(Table *table, const uint32_t *cards, int count, bool faceUp, float x, float y)
{
    if (count <= 0 || count > TABLE_MAX_CARDS - table->cardCount)
        return -1;
    int first = table->cardCount;
    for (int i = 0; i < count; i++, table->cardCount++)
        table->cards[table->cardCount] =
            (TableCard){.card = cards[i], .below = table->cardCount + 1, .faceUp = faceUp};
    table->cards[table->cardCount - 1].below = -1;
    return addStack(table, x, y, 0, first, count);
}

int tableFind(const Table *table, uint32_t id)
{
    for (int i = 0; i < table->stackCount; i++)
        if (table->stacks[i].id == id)
            return i;
    return -1;
}

int tableDeck(const Table *table)
{
    int deck = tableFind(table, table->deck);
    for (int i = 0; i < table->stackCount && deck < 0 && !table->layout.ownDeck; i++)
        if (table->stacks[i].count > 1)
            deck = i;
    return deck < 0 && table->stackCount > 0 && !table->layout.ownDeck ? 0 : deck;
}

const char *tableName(const Table *table, int stack)
{
    int name = table->stacks[stack].name;
    return name < 0 ? "" : table->names[name];
}

void tableSetName(Table *table, int stack, const char *name)
{
    int slot = -1;
    if (*name) {
        // One that no other stack uses. If there is none, the stack just stays without a name.
        for (int i = 0; i < TABLE_NAMES && slot < 0; i++) {
            bool used = false;
            for (int other = 0; other < table->stackCount && !used; other++)
                used = other != stack && table->stacks[other].name == i;
            if (!used)
                slot = i;
        }
        if (slot >= 0)
            textCopy(table->names[slot], TABLE_NAME, name, strlen(name));
    }
    table->stacks[stack].name = slot;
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
    s->shuffles++;
    s->top = order[0];
    for (int i = 0; i < count; i++)
        table->cards[order[i]].below = i + 1 < count ? order[i + 1] : -1;
}

void tableFlipTop(Table *table, int stack)
{
    TableCard *card = &table->cards[table->stacks[stack].top];
    card->faceUp = !card->faceUp;
}

void tableFlipAll(Table *table, int stack)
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

void tableTap(Table *table, int stack, float degrees)
{
    float *rotation = &table->stacks[stack].rotation, facing = table->layout.facing;
    *rotation = fabsf(remainderf(*rotation - facing, 360)) < 1 ? fmodf(facing + degrees, 360) : facing;
}

// --- Moving cards ---

// The index of the link to the nth card from the top: a card's, or -1 for the stack's own.
static int cardAbove(const Table *table, int stack, int position)
{
    int above = -1;
    for (int card = table->stacks[stack].top; position > 0; position--) {
        above = card;
        card = table->cards[card].below;
    }
    return above;
}

int tableCardAt(const Table *table, TablePlace place)
{
    if (place.kind == IN_HAND)
        return table->hands[place.index].cards[place.position];
    int above = cardAbove(table, place.index, place.position);
    return above < 0 ? table->stacks[place.index].top : table->cards[above].below;
}

static int takeCard(Table *table, TablePlace from)
{
    int card = tableCardAt(table, from);
    if (from.kind == IN_HAND) {
        TableHand *hand = &table->hands[from.index];
        hand->count--;
        memmove(&hand->cards[from.position], &hand->cards[from.position + 1],
                (hand->count - from.position) * sizeof *hand->cards);
        return card;
    }
    TableStack *stack = &table->stacks[from.index];
    int above = cardAbove(table, from.index, from.position);
    if (above < 0)
        stack->top = table->cards[card].below;
    else
        table->cards[above].below = table->cards[card].below;
    table->cards[card].below = -1;
    if (--stack->count == 0)
        removeStack(table, from.index);
    return card;
}

static void putInHand(Table *table, int card, int index, int position)
{
    TableHand *hand = &table->hands[index];
    if (position < 0 || position > hand->count)
        position = hand->count;
    memmove(&hand->cards[position + 1], &hand->cards[position], (hand->count - position) * sizeof *hand->cards);
    hand->cards[position] = card;
    hand->count++;
    table->cards[card].faceUp = true;
}

// Takes a stack of one into a zone, before the card at the position. Returns its new number.
static int putInZone(Table *table, int stack, int index, int position)
{
    const GameZone *zone = &table->layout.zones[index];
    TableStack moved = table->stacks[stack];
    removeStack(table, stack);
    int at = table->stackCount;
    for (int i = 0, count = 0; i < table->stackCount && position >= 0; i++)
        if (table->stacks[i].zone == index && count++ == position) {
            at = i;
            break;
        }
    memmove(&table->stacks[at + 1], &table->stacks[at], (table->stackCount - at) * sizeof *table->stacks);
    moved.zone = index;
    moved.rotation = fmodf(zone->rotation + zone->cardRotation, 360);
    table->stacks[at] = moved;
    table->stackCount++;
    if (zone->face != FACE_ANY)
        table->cards[moved.top].faceUp = zone->face == FACE_UP;
    tableArrange(table);
    return at;
}

TablePlace tableMove(Table *table, TablePlace from, TablePlace to)
{
    if (from.kind == ON_STACK && to.kind == IN_ZONE && table->stacks[from.index].zone == to.index &&
        to.position > 0) {
        // Positions count without the card itself, which leaves first.
        for (int i = 0, count = 0; i <= from.index; i++)
            if (table->stacks[i].zone == to.index && i == from.index && count < to.position)
                to.position--;
            else
                count += table->stacks[i].zone == to.index;
    }
    bool same = from.kind == to.kind && from.index == to.index;
    if (same && (from.kind == IN_HAND || table->stacks[from.index].count > 1) && to.position > from.position)
        to.position--;
    if (same && from.kind == ON_STACK && table->stacks[from.index].count == 1)
        return from;
    bool shifts = from.kind == ON_STACK && to.kind == ON_STACK && table->stacks[from.index].count == 1 &&
                  from.index < to.index;
    int card = takeCard(table, from);
    bool faceUp = table->cards[card].faceUp;
    if (shifts)
        to.index--;
    if (to.kind == IN_HAND) {
        TableHand *hand = &table->hands[to.index];
        int position = to.position < 0 || to.position > hand->count ? hand->count : to.position;
        putInHand(table, card, to.index, position);
        if (from.kind == IN_HAND)
            table->cards[card].faceUp = faceUp;
        return (TablePlace){.kind = IN_HAND, .index = to.index, .position = position};
    }
    if (to.kind == ON_STACK) {
        TableStack *stack = &table->stacks[to.index];
        int position = to.position < 0 || to.position > stack->count ? stack->count : to.position;
        int above = cardAbove(table, to.index, position);
        table->cards[card].faceUp = table->cards[stack->top].faceUp;
        if (above < 0) {
            table->cards[card].below = stack->top;
            stack->top = card;
        } else {
            table->cards[card].below = table->cards[above].below;
            table->cards[above].below = card;
        }
        stack->count++;
        return (TablePlace){.kind = ON_STACK, .index = to.index, .position = position};
    }
    int stack = addStack(table, to.x, to.y, to.rotation, card, 1);
    if (to.kind == IN_ZONE)
        stack = putInZone(table, stack, to.index, to.position);
    return (TablePlace){.kind = ON_STACK, .index = stack};
}

void tableMoveAll(Table *table, int stack, int hand, int position)
{
    if (position < 0 || position > table->hands[hand].count)
        position = table->hands[hand].count;
    for (int count = table->stacks[stack].count; count > 0; count--)
        putInHand(table, takeCard(table, (TablePlace){.index = stack}), hand, position++);
}

int tableDeal(Table *table, int stack, int hand, int count)
{
    int dealt = 0, all = table->stacks[stack].count;
    for (; dealt < count && dealt < all; dealt++)
        putInHand(table, takeCard(table, (TablePlace){.index = stack}), hand, -1);
    return dealt;
}

// --- Deleting ---

// Forgets a card that is nowhere. The last one takes its place in the list.
static void forgetCard(Table *table, int card)
{
    int last = --table->cardCount;
    if (card == last)
        return;
    table->cards[card] = table->cards[last];
    for (int i = 0; i < table->cardCount; i++)
        if (table->cards[i].below == last)
            table->cards[i].below = card;
    for (int i = 0; i < table->stackCount; i++)
        if (table->stacks[i].top == last)
            table->stacks[i].top = card;
    for (int h = 0; h < table->handCount; h++)
        for (int i = 0; i < table->hands[h].count; i++)
            if (table->hands[h].cards[i] == last)
                table->hands[h].cards[i] = card;
}

void tableDelete(Table *table, TablePlace place)
{
    forgetCard(table, takeCard(table, place));
}

void tableDeleteStack(Table *table, int stack)
{
    for (int count = table->stacks[stack].count; count > 0; count--)
        tableDelete(table, (TablePlace){.index = stack});
}

// --- Whole stacks ---

bool tableSetCards(Table *table, int stack, const TableCard *cards, int count)
{
    TableStack *s = &table->stacks[stack];
    if (count <= 0 || count > TABLE_MAX_CARDS - table->cardCount + s->count)
        return false;
    while (s->top >= 0) {
        int card = s->top;
        s->top = table->cards[card].below;
        forgetCard(table, card); // may also change where the top one is
    }
    s->top = table->cardCount;
    s->count = count;
    for (int i = 0; i < count; i++, table->cardCount++)
        table->cards[table->cardCount] = (TableCard){
            .card = cards[i].card, .below = i + 1 < count ? table->cardCount + 1 : -1, .faceUp = cards[i].faceUp};
    return true;
}

bool tableAddStack(Table *table, const TableStack *stack, const TableCard *cards, int count)
{
    if (table->stackCount == TABLE_MAX_CARDS)
        return false;
    TableStack *added = &table->stacks[table->stackCount];
    *added = *stack;
    added->top = added->name = -1;
    added->count = 0;
    table->stackCount++;
    if (tableSetCards(table, table->stackCount - 1, cards, count))
        return true;
    table->stackCount--;
    return false;
}

// --- Moving stacks ---

int tableRaise(Table *table, int stack)
{
    TableStack raised = table->stacks[stack];
    removeStack(table, stack);
    raised.zone = -1;
    table->stacks[table->stackCount] = raised;
    return table->stackCount++;
}

void tablePutAbove(Table *table, int stack, int below)
{
    TableStack moved = table->stacks[stack];
    int to = below < stack ? below + 1 : below;
    if (to < stack)
        memmove(&table->stacks[to + 1], &table->stacks[to], (stack - to) * sizeof *table->stacks);
    else
        memmove(&table->stacks[stack], &table->stacks[stack + 1], (to - stack) * sizeof *table->stacks);
    table->stacks[to] = moved;
}

int tableSplitTop(Table *table, int stack)
{
    const TableStack *s = &table->stacks[stack];
    if (s->count == 1)
        return tableRaise(table, stack);
    TablePlace to = {.kind = ON_TABLE, .x = s->x, .y = s->y, .rotation = s->rotation};
    return tableMove(table, (TablePlace){.index = stack}, to).index;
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

// Where in a zone a card at the point would go, not counting the given stack.
static int zonePosition(const Table *table, int index, float x, float y, int except)
{
    const GameZone *zone = &table->layout.zones[index];
    float localX, localY;
    toLocal(zone->x, zone->y, zone->rotation, x, y, &localX, &localY);
    float along = zone->kind == ZONE_ROW ? localX : localY;
    int position = 0;
    for (int i = 0; i < table->stackCount; i++) {
        if (i == except || table->stacks[i].zone != index)
            continue;
        toLocal(zone->x, zone->y, zone->rotation, table->stacks[i].x, table->stacks[i].y, &localX, &localY);
        position += along > (zone->kind == ZONE_ROW ? localX : localY);
    }
    return position;
}

TablePlace tableDropTarget(const Table *table, int stack)
{
    const TableLayout *layout = &table->layout;
    const TableStack *moved = &table->stacks[stack];
    TablePlace target = {.kind = ON_TABLE,
                         .x = place(moved->x, layout->gridX, layout->matWidth),
                         .y = place(moved->y, layout->gridY, layout->matHeight),
                         .rotation = moved->rotation};
    int zone = moved->count == 1 ? tableZoneAt(table, moved->x, moved->y, 1 << ZONE_ROW | 1 << ZONE_COLUMN) : -1;
    if (zone >= 0) {
        target.kind = IN_ZONE;
        target.index = zone;
        target.position = zonePosition(table, zone, moved->x, moved->y, stack);
        return target;
    }
    for (int i = table->stackCount - 1; i >= 0; i--) {
        const TableStack *other = &table->stacks[i];
        if (i == stack || other->zone >= 0 || (layout->keepSingle && other->count == 1))
            continue;
        // Close enough to be meant as "on top", but not so far that fanned-out cards join up.
        float localX, localY;
        toLocal(other->x, other->y, other->rotation, target.x, target.y, &localX, &localY);
        if (fabsf(localX) < layout->cardWidth * 0.35f && fabsf(localY) < layout->cardHeight * 0.2f) {
            target.kind = ON_STACK;
            target.index = i;
            break;
        }
    }
    return target;
}

int tableStackOn(Table *table, int stack, int target)
{
    TableStack *moved = &table->stacks[stack], *below = &table->stacks[target];
    if (moved->count == 1)
        return tableMove(table, (TablePlace){.index = stack}, (TablePlace){.index = target}).index;
    int bottom = moved->top;
    while (table->cards[bottom].below >= 0)
        bottom = table->cards[bottom].below;
    table->cards[bottom].below = below->top;
    below->top = moved->top;
    below->count += moved->count;
    if (below->name < 0)
        below->name = moved->name;
    if (moved->id == table->deck)
        table->deck = below->id;
    removeStack(table, stack);
    return target > stack ? target - 1 : target;
}

int tableDrop(Table *table, int stack)
{
    TablePlace target = tableDropTarget(table, stack);
    if (target.kind == ON_STACK)
        return tableStackOn(table, stack, target.index);
    if (target.kind == IN_ZONE)
        return putInZone(table, stack, target.index, target.position);
    table->stacks[stack].x = target.x;
    table->stacks[stack].y = target.y;
    return stack;
}

int tableStackAt(const Table *table, float x, float y)
{
    for (int i = table->stackCount - 1; i >= 0; i--) {
        const TableStack *stack = &table->stacks[i];
        float localX, localY;
        toLocal(stack->x, stack->y, stack->rotation, x, y, &localX, &localY);
        if (fabsf(localX) <= table->layout.cardWidth / 2 && fabsf(localY) <= table->layout.cardHeight / 2)
            return i;
    }
    return -1;
}

// Half of how far a rotated rectangle reaches to the sides and up.
static void reachOf(float width, float height, float rotation, float *x, float *y)
{
    float sine = fabsf(sinf(rotation * RADIANS)), cosine = fabsf(cosf(rotation * RADIANS));
    *x = (width * cosine + height * sine) / 2;
    *y = (width * sine + height * cosine) / 2;
}

static bool isFree(const Table *table, float x, float y)
{
    const TableLayout *layout = &table->layout;
    float width, height, ownWidth, ownHeight; // half of them
    reachOf(layout->cardWidth, layout->cardHeight, layout->facing, &ownWidth, &ownHeight);
    const float slack = 0.01f; // for rounding
    for (int i = 0; i < table->stackCount; i++) {
        const TableStack *stack = &table->stacks[i];
        reachOf(layout->cardWidth, layout->cardHeight, stack->rotation, &width, &height);
        if (fabsf(stack->x - x) < width + ownWidth - slack &&
            fabsf(stack->y - y) < height + ownHeight - slack)
            return false;
    }
    for (int i = 0; i < layout->zoneCount; i++) {
        const GameZone *zone = &layout->zones[i];
        reachOf(zone->width, zone->height, zone->rotation, &width, &height);
        if (fabsf(zone->x - x) < width && fabsf(zone->y - y) < height)
            return false;
    }
    return true;
}

bool tableFindSpace(const Table *table, float left, float top, float right, float bottom, float *x, float *y)
{
    const TableLayout *layout = &table->layout;
    float stepX = layout->gridX > 0 ? layout->gridX : 0.5f, stepY = layout->gridY > 0 ? layout->gridY : 0.5f;
    float width, height; // half of them
    reachOf(layout->cardWidth, layout->cardHeight, layout->facing, &width, &height);
    float limitX = layout->matWidth / 2 - width, limitY = layout->matHeight / 2 - height;
    left = fmaxf(left + width, -limitX);
    right = fminf(right - width, limitX);
    top = fmaxf(top + height, -limitY);
    bottom = fminf(bottom - height, limitY);
    for (*y = ceilf(top / stepY) * stepY; *y <= bottom; *y += stepY)
        for (*x = ceilf(left / stepX) * stepX; *x <= right; *x += stepX)
            if (isFree(table, *x, *y))
                return true;
    return false;
}

// --- Hands ---

bool tableAddHand(Table *table)
{
    if (table->handCount == TABLE_MAX_HANDS)
        return false;
    table->hands[table->handCount++].count = 0;
    return true;
}

void tableRemoveHand(Table *table, int hand)
{
    while (table->hands[hand].count > 0)
        tableDelete(table, (TablePlace){.kind = IN_HAND, .index = hand, .position = table->hands[hand].count - 1});
    if (table->handCount == 1)
        return;
    table->handCount--;
    memmove(&table->hands[hand], &table->hands[hand + 1], (table->handCount - hand) * sizeof *table->hands);
    if (table->currentHand > hand || table->currentHand == table->handCount)
        table->currentHand--;
}

// --- Dice and counters ---

int tableAddItem(Table *table, int sides, int value, int color, float x, float y)
{
    if (table->itemCount == TABLE_MAX_ITEMS)
        return -1;
    table->items[table->itemCount] = (TableItem){.sides = sides, .color = color, .id = ++table->nextId};
    tableSetValue(table, table->itemCount, value);
    tableMoveItem(table, table->itemCount, x, y);
    return table->itemCount++;
}

int tableFindItem(const Table *table, uint32_t id)
{
    for (int i = 0; i < table->itemCount; i++)
        if (table->items[i].id == id)
            return i;
    return -1;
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

void tableRotateItem(Table *table, int item, float degrees)
{
    table->items[item].rotation = fmodf(table->items[item].rotation + degrees, 360);
}

void tableRoll(Table *table, int item)
{
    table->items[item].rolls++;
    table->items[item].value = randomBelow(table, table->items[item].sides) + 1;
}

void tableSetSides(Table *table, int item, int sides)
{
    table->items[item].sides = limit(sides, 1, TABLE_MAX_SIDES);
    tableSetValue(table, item, table->items[item].value);
}

void tableSetValue(Table *table, int item, int value)
{
    TableItem *it = &table->items[item];
    it->value = it->sides ? limit(value, 1, it->sides) : limit(value, TABLE_MIN_COUNTER, TABLE_MAX_COUNTER);
}

int tableMergeCounter(Table *table, int item)
{
    TableItem *moved = &table->items[item];
    for (int i = 0; i < table->itemCount; i++) {
        const TableItem *other = &table->items[i];
        // Counters at 0 only mark something.
        if (i == item || moved->sides || other->sides || moved->value == 0 || other->value == 0 ||
            hypotf(other->x - moved->x, other->y - moved->y) > COUNTER_SIZE)
            continue;
        tableSetValue(table, item, moved->value + other->value);
        tableRemoveItem(table, i);
        return i < item ? item - 1 : item;
    }
    return item;
}

int tableSum(const Table *table, int zone, int *count)
{
    int sum = 0;
    *count = 0;
    for (int i = 0; i < table->itemCount; i++) {
        const TableItem *item = &table->items[i];
        const GameZone *z = &table->layout.zones[zone];
        float localX, localY;
        toLocal(z->x, z->y, z->rotation, item->x, item->y, &localX, &localY);
        if (item->sides && fabsf(localX) <= z->width / 2 && fabsf(localY) <= z->height / 2) {
            sum += item->value;
            ++*count;
        }
    }
    return sum;
}
