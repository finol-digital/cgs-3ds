// SPDX-License-Identifier: MIT

#include "setup.h"

#include "text.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

TableLayout setupLayout(const Game *game)
{
    return (TableLayout){.cardWidth = game->cardWidth,
                         .cardHeight = game->cardHeight,
                         .matWidth = game->matWidth,
                         .matHeight = game->matHeight,
                         .gridX = game->gridX,
                         .gridY = game->gridY,
                         .zones = game->zones,
                         .zoneCount = game->zoneCount};
}

float setupRotation(const Game *game, uint32_t card)
{
    int32_t degrees = 0;
    const Pack *pack = &game->pack;
    if (game->cardRotationProperty >= 0) {
        const char *value = packRawProperty(pack, &pack->cards[card], game->cardRotationProperty);
        if (*value && textInteger(value, strlen(value), &degrees))
            return -(float)(degrees % 360);
    }
    return game->cardRotation;
}

// --- Where decks go ---

static int groupsBefore(const Game *game, int extra)
{
    int count = 0;
    for (int i = 0; i < extra; i++) {
        bool first = true;
        for (int j = 0; j < i && first; j++)
            first = strcmp(game->extras[i].group, game->extras[j].group) != 0;
        count += first;
    }
    return count;
}

static bool usePosition(const Game *game, int index, float *x, float *y)
{
    if (index < 0 || index >= game->positionCount)
        return false;
    *x = game->positions[index].x;
    *y = game->positions[index].y;
    return true;
}

static float snap(float position, float grid)
{
    return grid > 0 ? roundf(position / grid) * grid : position;
}

// The extra is -1 for the main deck. X and y are those of the main deck, if there is one already.
static void findPosition(const Table *table, const Game *game, int extra, int number, SetupArea area, float *x, float *y)
{
    // Each player has a block, for the first deck. More of them go where there is space.
    // The positions are either in blocks, one for each deck that is loaded, or just for one stack after another.
    int slots = 1 + groupsBefore(game, game->extraCount), stacks = 0;
    for (int i = 0; i < table->stackCount; i++)
        stacks += table->stacks[i].count > 1 || table->stacks[i].name >= 0; // not loose cards
    bool blocks = game->positionCount % slots == 0;
    int block = area.seat == 0 ? table->decksLoaded : table->decksLoaded == 0 ? area.seat - 1 : game->positionCount;
    if (blocks && usePosition(game, block * slots + (extra < 0 ? 0 : 1 + groupsBefore(game, extra)), x, y))
        return;
    if (!(blocks && area.seat > 0) && usePosition(game, stacks, x, y))
        return;
    if (number > 0) {
        // Beside the main deck, to the right of it as the player sees it
        float width = number * (game->cardWidth + (game->gridX > 0 ? game->gridX : 0.25f));
        float turned = area.rotation * 3.14159265f / 180;
        float besideX = snap(*x + width * cosf(turned), game->gridX), besideY = snap(*y + width * sinf(turned), game->gridY);
        if (fabsf(besideX) <= game->matWidth / 2 && fabsf(besideY) <= game->matHeight / 2 &&
            tableStackAt(table, besideX, besideY) < 0) {
            *x = besideX;
            *y = besideY;
            return;
        }
    }
    if (!tableFindSpace(table, area.left, area.top, area.right, area.bottom, x, y) &&
        !tableFindSpace(table, -game->matWidth / 2, -game->matHeight / 2, game->matWidth / 2, game->matHeight / 2, x, y)) {
        *x = snap((area.left + area.right) / 2, game->gridX);
        *y = snap((area.top + area.bottom) / 2, game->gridY);
    }
}

// --- Decks ---

static void addStack(Setup *setup, Table *table, const Game *game, const Deck *deck, int extra, SetupArea area,
                     float *x, float *y)
{
    static uint32_t cards[TABLE_MAX_CARDS];
    int count = 0;
    for (int i = 0; i < deck->count; i++)
        if (deckExtra(game, deck->cards[i]) == extra)
            cards[count++] = deck->cards[i];
    if (count == 0)
        return;
    float toX = *x, toY = *y;
    findPosition(table, game, extra, setup->stackCount, area, &toX, &toY);
    int stack = tableAddCards(table, cards, count, false, toX, toY);
    table->stacks[stack].rotation = area.rotation;
    const char *own = game->deckName[0] ? game->deckName : deck->name;
    tableSetName(table, stack, extra < 0 ? own : game->extras[extra].title);
    if (extra < 0)
        tableShuffle(table, stack);
    if (setup->stackCount == 0) {
        *x = toX;
        *y = toY;
        table->deck = table->stacks[stack].id;
    }
    setup->stacks[setup->stackCount++] = table->stacks[stack].id;
}

static bool isPlayed(const Setup *setup, int card)
{
    for (int i = 0; i < setup->playCount; i++)
        if (setup->plays[i].place == card)
            return true;
    return false;
}

// The first card of each stack that a query finds, for each of the game's queries.
static void findPlays(Setup *setup, const Table *table, const Game *game, const Search *search, int number)
{
    static Filters filters;
    uint32_t *found = game->playCardCount > 0 ? malloc(game->pack.cardCount * sizeof *found) : NULL;
    bool *matches = found ? malloc(game->pack.cardCount * sizeof *matches) : NULL;
    for (int p = 0; matches && p < game->playCardCount; p++) {
        const GamePlayCard *play = &game->playCards[p];
        if (play->deck != 0 && play->deck != number)
            continue;
        filtersParse(&filters, play->query);
        int count = searchCards(search, &filters, false, found);
        memset(matches, 0, game->pack.cardCount * sizeof *matches);
        for (int i = 0; i < count; i++)
            matches[found[i]] = true;
        for (int s = 0; s < setup->stackCount; s++) {
            int card = table->stacks[tableFind(table, setup->stacks[s])].top;
            while (card >= 0 && (!matches[table->cards[card].card] || isPlayed(setup, card)))
                card = table->cards[card].below;
            if (card >= 0 && setup->playCount < SETUP_MAX_PLAYS)
                setup->plays[setup->playCount++] = (SetupPlay){setup->stacks[s], table->cards[card].card, card, play};
        }
    }
    free(matches);
    free(found);
}

bool setupDeck(Setup *setup, Table *table, const Game *game, const Search *search, const Deck *deck, SetupArea area)
{
    memset(setup, 0, sizeof *setup);
    if (deck->count == 0 || deck->count > TABLE_MAX_CARDS - table->cardCount)
        return false;
    float x = 0, y = 0;
    addStack(setup, table, game, deck, -1, area, &x, &y);
    for (int i = 0; i < game->extraCount; i++)
        addStack(setup, table, game, deck, i, area, &x, &y);
    for (int i = 0; i < game->boardCount; i++)
        for (int c = 0; c < deck->count; c++)
            if (strcmp(packString(&game->pack, game->pack.cards[deck->cards[c]].id), game->boards[i].card) == 0)
                table->boards |= 1u << i;
    findPlays(setup, table, game, search, area.seat > 0 ? area.seat : table->decksLoaded + 1);
    table->decksLoaded++;
    return true;
}

void setupShared(Setup *setup, const Table *table, const Game *game, const Search *search, int stack, int seat)
{
    memset(setup, 0, sizeof *setup);
    setup->stacks[setup->stackCount++] = table->stacks[stack].id;
    findPlays(setup, table, game, search, seat);
}

void setupPlay(const Setup *setup, Table *table)
{
    for (int i = 0; i < setup->playCount; i++) {
        const SetupPlay *play = &setup->plays[i];
        int stack = tableFind(table, play->stack), position = 0;
        if (stack < 0)
            continue;
        for (int card = table->stacks[stack].top; card >= 0 && table->cards[card].card != play->card; card = table->cards[card].below)
            position++;
        if (position == table->stacks[stack].count)
            continue;
        TablePlace to = {.kind = ON_TABLE, .x = play->play->x, .y = play->play->y, .rotation = play->play->rotation};
        TablePlace now = tableMove(table, (TablePlace){.index = stack, .position = position}, to);
        table->cards[tableCardAt(table, now)].faceUp = true;
        tableDrop(table, now.index); // into a zone, if there is one
    }
}
