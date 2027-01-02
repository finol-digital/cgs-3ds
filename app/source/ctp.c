// SPDX-License-Identifier: MIT

#include "ctp.h"

#include "text.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NEW_CARD 0x7FFF // instead of a number: the card's id follows
#define FACE_UP_BIT 0x8000
#define CARD_ID 256
#define MAX_POSITION 1000

// --- Bytes ---

void ctpPut(CtpWriter *w, uint32_t value, int bytes)
{
    if (w->failed || w->capacity - w->length < (size_t)bytes) {
        w->failed = true;
        return;
    }
    for (int i = 0; i < bytes; i++)
        w->data[w->length++] = value >> (8 * i);
}

void ctpPutFloat(CtpWriter *w, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    ctpPut(w, bits, 4);
}

void ctpPutString(CtpWriter *w, const char *text)
{
    size_t length = strlen(text);
    if (length > 255)
        length = 255;
    ctpPut(w, length, 1);
    if (w->failed || w->capacity - w->length < length) {
        w->failed = true;
        return;
    }
    memcpy(w->data + w->length, text, length);
    w->length += length;
}

uint32_t ctpGet(CtpReader *r, int bytes)
{
    uint32_t value = 0;
    if (r->failed || r->end - r->at < bytes) {
        r->failed = true;
        return 0;
    }
    for (int i = 0; i < bytes; i++)
        value |= (uint32_t)*r->at++ << (8 * i);
    return value;
}

float ctpGetFloat(CtpReader *r, float limit)
{
    uint32_t bits = ctpGet(r, 4);
    float value;
    memcpy(&value, &bits, 4);
    if (!(fabsf(value) <= limit)) { // also if it is not a number
        r->failed = true;
        return 0;
    }
    return value;
}

void ctpGetString(CtpReader *r, char *text, size_t size)
{
    size_t length = ctpGet(r, 1);
    text[0] = '\0';
    if (r->failed || (size_t)(r->end - r->at) < length) {
        r->failed = true;
        return;
    }
    textCopy(text, size, (const char *)r->at, length);
    r->at += length;
}

static int getInt(CtpReader *r, int bytes, int low, int high)
{
    int32_t value = bytes == 2 ? (int16_t)ctpGet(r, 2) : (int32_t)ctpGet(r, bytes);
    if (value < low || value > high) {
        r->failed = true;
        return low;
    }
    return value;
}

// --- Players ---

void ctpPutPlayer(CtpWriter *w, const CtpPlayer *player)
{
    ctpPutString(w, player->name);
    ctpPut(w, player->points, 4);
    ctpPut(w, player->hand, 2);
    ctpPut(w, player->held, 2);
    ctpPut(w, player->deck, 4);
}

void ctpGetPlayer(CtpReader *r, CtpPlayer *player)
{
    ctpGetString(r, player->name, sizeof player->name);
    player->points = getInt(r, 4, -TABLE_MAX_POINTS, TABLE_MAX_POINTS);
    player->hand = getInt(r, 2, 0, TABLE_MAX_CARDS);
    player->held = getInt(r, 2, 0, TABLE_MAX_CARDS);
    player->deck = ctpGet(r, 4);
}

// --- Cards ---

static const Pack *s_sorted; // qsort() has no way to pass it

static int compareIds(const void *a, const void *b)
{
    return strcmp(packString(s_sorted, s_sorted->cards[*(const uint32_t *)a].id),
                  packString(s_sorted, s_sorted->cards[*(const uint32_t *)b].id));
}

bool ctpIndexOpen(CtpIndex *index, const Pack *pack)
{
    index->pack = pack;
    index->order = malloc((pack->cardCount + 1) * sizeof *index->order);
    if (!index->order)
        return false;
    for (uint32_t i = 0; i < pack->cardCount; i++)
        index->order[i] = i;
    s_sorted = pack;
    qsort(index->order, pack->cardCount, sizeof *index->order, compareIds);
    return true;
}

void ctpIndexClose(CtpIndex *index)
{
    free(index->order);
    index->order = NULL;
}

static uint32_t findCard(const CtpIndex *index, const char *id)
{
    uint32_t low = 0, high = index->pack->cardCount;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2, card = index->order[middle];
        int order = strcmp(id, packString(index->pack, index->pack->cards[card].id));
        if (order == 0)
            return card;
        if (order < 0)
            high = middle;
        else
            low = middle + 1;
    }
    return PACK_NONE;
}

bool ctpCardsOpen(CtpCards *cards, const Pack *pack, bool sending)
{
    memset(cards, 0, sizeof *cards);
    if (sending)
        cards->numbers = calloc(pack->cardCount + 1, sizeof *cards->numbers);
    else
        cards->cards = malloc((pack->cardCount + 1) * sizeof *cards->cards);
    return cards->numbers || cards->cards;
}

void ctpCardsClose(CtpCards *cards)
{
    free(cards->numbers);
    free(cards->cards);
    memset(cards, 0, sizeof *cards);
}

static void putCard(CtpWriter *w, const TableCard *card, bool faceUp, const Pack *pack, CtpCards *cards)
{
    int face = faceUp ? FACE_UP_BIT : 0, number = cards->numbers[card->card];
    if (number > 0) {
        ctpPut(w, (number - 1) | face, 2);
        return;
    }
    ctpPut(w, NEW_CARD | face, 2);
    ctpPutString(w, packString(pack, pack->cards[card->card].id));
    if (cards->count == NEW_CARD)
        w->failed = true;
    else
        cards->numbers[card->card] = ++cards->count;
}

static TableCard getCard(CtpReader *r, const CtpIndex *index, CtpCards *cards)
{
    char id[CARD_ID];
    uint32_t value = ctpGet(r, 2);
    int number = value & ~FACE_UP_BIT;
    if (number == NEW_CARD) {
        ctpGetString(r, id, sizeof id);
        uint32_t card = r->failed ? PACK_NONE : findCard(index, id);
        number = cards->count;
        if (card == PACK_NONE || number == NEW_CARD || (uint32_t)number >= index->pack->cardCount)
            r->failed = true;
        else
            cards->cards[cards->count++] = card;
    }
    if (number >= cards->count)
        r->failed = true;
    return (TableCard){.card = r->failed ? 0 : cards->cards[number], .below = -1, .faceUp = (value & FACE_UP_BIT) != 0};
}

// --- Comparing ---

// Like tableFind(), but looks first at where it probably is.
static int findNear(const Table *table, uint32_t id, int near)
{
    return near < table->stackCount && table->stacks[near].id == id ? near : tableFind(table, id);
}

static bool sameCards(const Table *a, const TableStack *stackA, const Table *b, const TableStack *stackB)
{
    int cardA = stackA->top, cardB = stackB->top;
    if (stackA->count != stackB->count || stackA->faceUp != stackB->faceUp)
        return false;
    for (; cardA >= 0 && cardB >= 0; cardA = a->cards[cardA].below, cardB = b->cards[cardB].below)
        if (a->cards[cardA].card != b->cards[cardB].card)
            return false;
    return true;
}

// The parts of a stack that differ, but not whether its order does.
static unsigned differences(const Table *a, int indexA, const Table *b, int indexB)
{
    const TableStack *stackA = &a->stacks[indexA], *stackB = &b->stacks[indexB];
    unsigned parts = 0;
    // Where cards are in a zone follows from their order.
    bool placed = stackA->zone < 0 || stackB->zone < 0;
    if (stackA->rotation != stackB->rotation || (placed && (stackA->x != stackB->x || stackA->y != stackB->y)))
        parts |= PART_PLACE;
    if (stackA->zone != stackB->zone || stackA->holder != stackB->holder || stackA->shuffles != stackB->shuffles ||
        strcmp(tableName(a, indexA), tableName(b, indexB)) != 0)
        parts |= PART_LOOK;
    if (!sameCards(a, stackA, b, stackB))
        parts |= PART_CARDS;
    return parts;
}

static bool sameItem(const TableItem *a, const TableItem *b)
{
    return a->x == b->x && a->y == b->y && a->rotation == b->rotation && a->sides == b->sides && a->value == b->value && a->color == b->color &&
           a->rolls == b->rolls && a->holder == b->holder;
}

bool ctpSame(const Table *a, const Table *b, uint32_t id)
{
    int stackA = tableFind(a, id), stackB = tableFind(b, id), itemA = tableFindItem(a, id), itemB = tableFindItem(b, id);
    if ((stackA < 0) != (stackB < 0) || (itemA < 0) != (itemB < 0))
        return false;
    return (stackA < 0 || differences(a, stackA, b, stackB) == 0) &&
           (itemA < 0 || sameItem(&a->items[itemA], &b->items[itemB]));
}

// Marks stacks which are new or have to move, so that the others stay in the order they are in.
static void findMoved(const Table *from, const Table *to, const int16_t *before, bool *moved)
{
    // The longest run of stacks whose order has not changed
    static int16_t last[TABLE_MAX_CARDS], previous[TABLE_MAX_CARDS];
    int length = 0;
    (void)from;
    for (int i = 0; i < to->stackCount; i++) {
        moved[i] = true;
        if (before[i] < 0)
            continue;
        int low = 0, high = length;
        while (low < high) {
            int middle = (low + high) / 2;
            if (before[last[middle]] < before[i])
                low = middle + 1;
            else
                high = middle;
        }
        previous[i] = low > 0 ? last[low - 1] : -1;
        last[low] = i;
        if (low == length)
            length++;
    }
    for (int i = length > 0 ? last[length - 1] : -1; i >= 0; i = previous[i])
        moved[i] = false;
}

static void touch(CtpTouched *touched, uint32_t id)
{
    if (touched && touched->count < CTP_MAX_TOUCHED)
        touched->ids[touched->count++] = id;
}

static void putStack(CtpWriter *w, const Table *table, int index, unsigned parts, const Pack *pack, CtpCards *cards)
{
    const TableStack *stack = &table->stacks[index];
    ctpPut(w, CHANGE_STACK, 1);
    ctpPut(w, stack->id, 4);
    ctpPut(w, parts, 1);
    if (parts & PART_PLACE) {
        ctpPutFloat(w, stack->x);
        ctpPutFloat(w, stack->y);
        ctpPutFloat(w, fmodf(stack->rotation, 360));
    }
    if (parts & PART_LOOK) {
        ctpPut(w, stack->zone, 1);
        ctpPut(w, stack->holder, 1);
        ctpPut(w, stack->shuffles, 1);
        ctpPutString(w, tableName(table, index));
    }
    if (parts & PART_CARDS) {
        ctpPut(w, stack->count, 2);
        for (int card = stack->top; card >= 0; card = table->cards[card].below)
            putCard(w, &table->cards[card], stack->faceUp, pack, cards);
    }
    if (parts & PART_ORDER)
        ctpPut(w, index > 0 ? table->stacks[index - 1].id : 0, 4);
}

int ctpDiff(const Table *from, const Table *to, CtpWriter *w, const Pack *pack, CtpCards *cards, CtpTouched *touched)
{
    static int16_t before[TABLE_MAX_CARDS]; // where each stack was, or -1
    static bool moved[TABLE_MAX_CARDS];
    int changes = 0;
    if (touched)
        touched->count = touched->moveCount = 0;

    for (int i = 0; i < from->stackCount; i++)
        if (findNear(to, from->stacks[i].id, i) < 0) {
            changes++;
            touch(touched, from->stacks[i].id);
            if (cards) {
                ctpPut(w, CHANGE_STACK_GONE, 1);
                ctpPut(w, from->stacks[i].id, 4);
            }
        }
    for (int i = 0; i < to->stackCount; i++)
        before[i] = findNear(from, to->stacks[i].id, i);
    findMoved(from, to, before, moved);
    for (int i = 0; i < to->stackCount; i++) {
        unsigned parts = before[i] < 0 ? PART_ALL : differences(from, before[i], to, i) | (moved[i] ? PART_ORDER : 0);
        if (!parts)
            continue;
        changes++;
        touch(touched, to->stacks[i].id);
        if (touched && (parts & PART_ORDER)) {
            touched->moves[touched->moveCount].id = to->stacks[i].id;
            touched->moves[touched->moveCount++].below = i > 0 ? to->stacks[i - 1].id : 0;
        }
        if (cards)
            putStack(w, to, i, parts, pack, cards);
    }

    for (int i = 0; i < from->itemCount; i++)
        if (tableFindItem(to, from->items[i].id) < 0) {
            changes++;
            touch(touched, from->items[i].id);
            if (cards) {
                ctpPut(w, CHANGE_ITEM_GONE, 1);
                ctpPut(w, from->items[i].id, 4);
            }
        }
    for (int i = 0; i < to->itemCount; i++) {
        const TableItem *item = &to->items[i];
        int old = tableFindItem(from, item->id);
        if (old >= 0 && sameItem(&from->items[old], item))
            continue;
        changes++;
        touch(touched, item->id);
        if (!cards)
            continue;
        ctpPut(w, CHANGE_ITEM, 1);
        ctpPut(w, item->id, 4);
        ctpPutFloat(w, item->x);
        ctpPutFloat(w, item->y);
        ctpPutFloat(w, fmodf(item->rotation, 360));
        ctpPut(w, item->sides, 2);
        ctpPut(w, item->value, 2);
        ctpPut(w, item->color, 1);
        ctpPut(w, item->rolls, 1);
        ctpPut(w, item->holder, 1);
    }

    if (to->boards & ~from->boards) {
        changes++;
        if (cards) {
            ctpPut(w, CHANGE_BOARDS, 1);
            ctpPut(w, to->boards, 4);
        }
    }
    return changes;
}

// --- Reading ---

static void getStack(CtpReader *r, CtpChange *change, const CtpIndex *index, CtpCards *cards, int zoneCount)
{
    TableStack *stack = &change->stack;
    change->parts = ctpGet(r, 1);
    if (change->parts == 0 || change->parts > PART_ALL)
        r->failed = true;
    if (change->parts & PART_PLACE) {
        stack->x = ctpGetFloat(r, MAX_POSITION);
        stack->y = ctpGetFloat(r, MAX_POSITION);
        stack->rotation = ctpGetFloat(r, 360);
    }
    if (change->parts & PART_LOOK) {
        stack->zone = (int8_t)ctpGet(r, 1);
        stack->holder = ctpGet(r, 1);
        stack->shuffles = ctpGet(r, 1);
        ctpGetString(r, change->name, sizeof change->name);
        if (stack->zone < -1 || stack->zone >= zoneCount)
            r->failed = true;
    }
    if (change->parts & PART_CARDS) {
        change->count = getInt(r, 2, 1, TABLE_MAX_CARDS);
        for (int i = 0; i < change->count && !r->failed; i++)
            change->cards[i] = getCard(r, index, cards);
    }
    if (change->parts & PART_ORDER)
        change->below = ctpGet(r, 4);
}

static void getItem(CtpReader *r, TableItem *item)
{
    item->x = ctpGetFloat(r, MAX_POSITION);
    item->y = ctpGetFloat(r, MAX_POSITION);
    item->rotation = ctpGetFloat(r, 360);
    item->sides = getInt(r, 2, 0, TABLE_MAX_SIDES);
    item->value = item->sides ? getInt(r, 2, 1, item->sides) : getInt(r, 2, TABLE_MIN_COUNTER, TABLE_MAX_COUNTER);
    item->color = getInt(r, 1, 0, TABLE_COLORS - 1);
    item->rolls = ctpGet(r, 1);
    item->holder = ctpGet(r, 1);
}

void ctpGetChange(CtpReader *r, CtpChange *change, const CtpIndex *index, CtpCards *cards, int zoneCount)
{
    memset(change, 0, offsetof(CtpChange, cards));
    if (r->failed || r->at == r->end)
        return;
    change->kind = getInt(r, 1, CHANGE_STACK, CHANGE_BOARDS);
    if (change->kind == CHANGE_BOARDS) {
        change->boards = ctpGet(r, 4);
    } else {
        change->id = ctpGet(r, 4);
        if (change->id == 0)
            r->failed = true;
        if (change->kind == CHANGE_STACK)
            getStack(r, change, index, cards, zoneCount);
        else if (change->kind == CHANGE_ITEM)
            getItem(r, &change->item);
    }
    if (r->failed)
        change->kind = CHANGE_NONE;
}

// --- Applying ---

static bool applyStack(Table *table, const CtpChange *change, uint32_t version)
{
    int index = tableFind(table, change->id);
    if (index < 0) {
        TableStack stack = change->stack;
        stack.id = change->id;
        if (change->parts != PART_ALL || tableFindItem(table, change->id) >= 0 ||
            !tableAddStack(table, &stack, change->cards, change->count))
            return false;
        index = table->stackCount - 1;
    } else if ((change->parts & PART_CARDS) && !tableSetCards(table, index, change->cards, change->count)) {
        return false;
    }
    TableStack *stack = &table->stacks[index];
    if (change->parts & PART_PLACE) {
        stack->x = change->stack.x;
        stack->y = change->stack.y;
        stack->rotation = change->stack.rotation;
    }
    if (change->parts & PART_LOOK) {
        stack->zone = change->stack.zone;
        stack->holder = change->stack.holder;
        stack->shuffles = change->stack.shuffles;
        if (strcmp(tableName(table, index), change->name) != 0)
            tableSetName(table, index, change->name);
    }
    stack->version = version;
    if (stack->zone >= 0 && stack->count > 1)
        return false;
    if (change->parts & PART_ORDER) {
        int below = change->below ? tableFind(table, change->below) : -1;
        // On top if the one underneath is gone
        tablePutAbove(table, index, below == index || (change->below && below < 0) ? table->stackCount - 1 : below);
    }
    return true;
}

bool ctpApply(Table *table, const CtpChange *change, uint32_t version)
{
    int index;
    switch (change->kind) {
    case CHANGE_STACK: return applyStack(table, change, version);
    case CHANGE_STACK_GONE:
        index = tableFind(table, change->id);
        if (index < 0)
            return false;
        tableDeleteStack(table, index);
        return true;
    case CHANGE_ITEM:
        index = tableFindItem(table, change->id);
        if (index < 0) {
            if (table->itemCount == TABLE_MAX_ITEMS || tableFind(table, change->id) >= 0)
                return false;
            index = table->itemCount++;
        }
        table->items[index] = change->item;
        table->items[index].id = change->id;
        table->items[index].version = version;
        return true;
    case CHANGE_ITEM_GONE:
        index = tableFindItem(table, change->id);
        if (index < 0)
            return false;
        tableRemoveItem(table, index);
        return true;
    case CHANGE_BOARDS: table->boards |= change->boards; return true;
    default: return false;
    }
}
