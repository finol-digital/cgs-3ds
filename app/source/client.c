// SPDX-License-Identifier: MIT

#include "client.h"

#include <stdlib.h>
#include <string.h>

#define CONNECT_TIME 15000 // milliseconds, as in CGS
#define SILENCE 120000 // the console's keyboard makes the host silent
#define PING_INTERVAL 5000
#define EDIT_INTERVAL 60 // so that moving something does not send every frame

static CtpWriter begin(Client *client)
{
    return (CtpWriter){.data = client->frame, .length = CTP_HEADER, .capacity = sizeof client->frame};
}

static void end(Client *client, const char *message)
{
    if (client->state == CLIENT_CLOSED)
        return;
    client->state = CLIENT_CLOSED;
    snprintf(client->message, sizeof client->message, "%s", message);
    linkClose(&client->link);
}

void clientStart(Client *client)
{
    client->state = CLIENT_CONNECTING;
    client->started = linkTime();
    CtpWriter w = begin(client);
    ctpPut(&w, CTP_VERSION, 1);
    linkSend(&client->link, CTP_HELLO, &w);
}

void clientClose(Client *client)
{
    linkUpdate(&client->link); // the last changes
    linkClose(&client->link);
    ctpIndexClose(&client->index);
    ctpCardsClose(&client->in);
    ctpCardsClose(&client->out);
    free(client->known);
    free(client->sent);
    client->known = client->sent = NULL;
    client->state = CLIENT_CLOSED;
}

const CtpPlayer *clientPlayer(const Client *client, int seat)
{
    for (int i = 0; i < client->playerCount; i++)
        if (client->players[i].seat == seat)
            return &client->players[i];
    return NULL;
}

// --- Joining ---

static CtpPlayer profileOf(const Table *table, const char *name)
{
    CtpPlayer player = {.points = table->points,
                        .hand = table->hands[table->currentHand].count,
                        .deck = tableFind(table, table->deck) >= 0 ? table->deck : 0};
    snprintf(player.name, sizeof player.name, "%s", name);
    for (int i = 0; i < table->handCount; i++)
        player.held += table->hands[i].count;
    return player;
}

static bool samePlayer(const CtpPlayer *a, const CtpPlayer *b)
{
    return strcmp(a->name, b->name) == 0 && a->points == b->points && a->hand == b->hand && a->held == b->held &&
           a->deck == b->deck;
}

static void sendProfile(Client *client, CtpType type, const CtpPlayer *player)
{
    CtpWriter w = begin(client);
    ctpPutPlayer(&w, player);
    linkSend(&client->link, type, &w);
    client->profile = *player;
}

void clientJoin(Client *client, const Game *game, Table *table, const char *name)
{
    client->pack = &game->pack;
    client->known = malloc(sizeof *client->known);
    client->sent = malloc(sizeof *client->sent);
    if (!client->known || !client->sent || !ctpIndexOpen(&client->index, client->pack) ||
        !ctpCardsOpen(&client->in, client->pack, false) || !ctpCardsOpen(&client->out, client->pack, true)) {
        end(client, "Not enough memory");
        return;
    }
    table->nextId = client->firstId;
    *client->known = *client->sent = *table;
    CtpPlayer player = profileOf(table, name);
    sendProfile(client, CTP_JOIN, &player);
    client->state = CLIENT_JOINING;
}

// --- Tables ---

// Goes back to another state, but keeps what only concerns the player.
static void resetTo(Table *table, const Table *to)
{
    Table *own = table;
    TableLayout layout = own->layout;
    uint64_t random = own->random;
    uint32_t nextId = own->nextId, deck = own->deck;
    int points = own->points, decks = own->decksLoaded, hand = own->currentHand;
    *own = *to;
    own->layout = layout;
    own->random = random;
    own->nextId = nextId;
    own->deck = deck;
    own->points = points;
    own->decksLoaded = decks;
    own->currentHand = hand < own->handCount ? hand : own->handCount - 1;
    tableArrange(own);
}

// Applies a change by somebody else to what this player sees.
static void takeChange(Client *client, Table *table, const CtpChange *change, unsigned *events)
{
    if (change->kind != CHANGE_BOARDS && !ctpSame(table, client->sent, change->id)) {
        resetTo(table, client->sent);
        *events |= CLIENT_UNDONE;
    }
    if (client->onChange && !(*events & CLIENT_STARTED))
        client->onChange(table, change);
    if (!ctpApply(client->sent, change, 0)) {
        // There is no more room for what was sent. Most likely, the server says so as well.
        *client->sent = *client->known;
        client->dropped = client->waiting;
        resetTo(table, client->sent);
        *events |= CLIENT_UNDONE;
    } else if (!ctpApply(table, change, 0)) {
        resetTo(table, client->sent); // no room for what was not sent yet
        *events |= CLIENT_UNDONE;
    }
}

static bool wasTouched(const Client *client, uint32_t id)
{
    for (int i = 0; client->waiting && i < client->touched.count; i++)
        if (client->touched.ids[i] == id)
            return true;
    return false;
}

// Puts the stacks in the order of the ids. All others stay on top.
static void sortStacks(Table *table, const uint32_t *ids, int count)
{
    int next = 0;
    for (int i = 0; i < count; i++) {
        int stack = tableFind(table, ids[i]);
        if (stack >= 0) {
            tablePutAbove(table, stack, next - 1);
            next++;
        }
    }
}

static bool sameOrder(const Table *a, const Table *b)
{
    for (int i = 0; i < a->stackCount; i++)
        if (a->stackCount != b->stackCount || a->stacks[i].id != b->stacks[i].id)
            return false;
    return a->stackCount == b->stackCount;
}

// The server has taken what was sent. Others may have changed the order of stacks before it did.
static void confirm(Client *client, Table *table)
{
    static uint32_t ids[TABLE_MAX_CARDS + 1];
    int count = 0;
    bool same = sameOrder(table, client->sent);
    for (int i = 0; i < client->known->stackCount; i++)
        if (tableFind(client->sent, client->known->stacks[i].id) >= 0)
            ids[count++] = client->known->stacks[i].id;
    for (int m = 0; m < client->touched.moveCount; m++) {
        uint32_t id = client->touched.moves[m].id, below = client->touched.moves[m].below;
        for (int i = 0; i < count; i++)
            if (ids[i] == id)
                memmove(&ids[i], &ids[i + 1], (--count - i) * sizeof *ids);
        int at = below ? count : 0;
        for (int i = 0; i < count && below; i++)
            if (ids[i] == below)
                at = i + 1;
        if (count == TABLE_MAX_CARDS)
            break;
        memmove(&ids[at + 1], &ids[at], (count++ - at) * sizeof *ids);
        ids[at] = id;
    }
    sortStacks(client->sent, ids, count);
    if (same)
        sortStacks(table, ids, count);
    tableArrange(table);
    *client->known = *client->sent;
}

// --- Frames ---

static void takeChanges(Client *client, Table *table, CtpReader *r, unsigned *events)
{
    CtpChange *change = &client->change;
    client->version = ctpGet(r, 4);
    if (client->state == CLIENT_JOINING) {
        client->state = CLIENT_PLAYING;
        *events |= CLIENT_STARTED;
    }
    for (;;) {
        ctpGetChange(r, change, &client->index, &client->in, table->layout.zoneCount);
        if (change->kind == CHANGE_NONE)
            break;
        *events |= CLIENT_CHANGED;
        if (!ctpApply(client->known, change, 0)) {
            end(client, "The table has more cards than fit this console");
            return;
        }
        // If it was also sent, the server was told too late, and is going to say so.
        if (client->dropped) {
            *client->sent = *client->known;
            resetTo(table, client->sent);
        } else if (!wasTouched(client, change->id)) {
            takeChange(client, table, change, events);
        }
    }
    if (r->failed)
        end(client, "The host's version of this game has other cards");
    tableArrange(client->known);
    tableArrange(client->sent);
    tableArrange(table);
}

static void takeAnswer(Client *client, Table *table, CtpReader *r, unsigned *events)
{
    uint32_t number = ctpGet(r, 4);
    bool allowed = ctpGet(r, 1);
    uint32_t version = ctpGet(r, 4);
    if (!client->waiting || number != client->number)
        return; // from before the game was restarted
    bool dropped = client->dropped;
    client->version = version;
    client->waiting = client->dropped = false;
    if (allowed && dropped) {
        end(client, "The table has more cards than fit this console");
        return;
    }
    if (allowed) {
        confirm(client, table);
        return;
    }
    *client->sent = *client->known;
    resetTo(table, client->known);
    *events |= CLIENT_UNDONE;
}

static void clearTable(Table *table, uint32_t nextId)
{
    TableLayout layout = table->layout;
    tableClear(table, &layout, table->random);
    table->nextId = nextId;
}

static void takeRestart(Client *client, Table *table, CtpReader *r, unsigned *events)
{
    client->version = ctpGet(r, 4);
    client->restartedBy = ctpGet(r, 1);
    client->waiting = client->dropped = false;
    client->profile.held = UINT16_MAX; // the host has forgotten it
    uint32_t nextId = table->nextId; // the old ones may still be on their way
    clearTable(table, nextId);
    clearTable(client->known, nextId);
    clearTable(client->sent, nextId);
    *events = (*events & ~CLIENT_UNDONE) | CLIENT_RESTARTED;
}

static void takePlayers(Client *client, CtpReader *r, unsigned *events)
{
    int count = ctpGet(r, 1);
    if (count > CTP_PLAYERS)
        r->failed = true;
    for (int i = 0; i < count && !r->failed; i++) {
        client->players[i].seat = ctpGet(r, 1);
        ctpGetPlayer(r, &client->players[i]);
    }
    if (r->failed)
        return;
    client->playerCount = count;
    *events |= CLIENT_PLAYERS;
}

static void takeWelcome(Client *client, CtpReader *r)
{
    ctpGet(r, 1); // the version, which the host has compared
    client->seat = ctpGet(r, 1);
    client->firstId = ctpGet(r, 4);
    ctpGetString(r, client->gameId, sizeof client->gameId);
    ctpGetString(r, client->gameName, sizeof client->gameName);
    if (client->seat < 1 || client->seat > CTP_PLAYERS)
        r->failed = true;
    client->state = CLIENT_WELCOMED;
}

static void handle(Client *client, Table *table, int type, CtpReader *r, unsigned *events)
{
    bool joined = table && (client->state == CLIENT_JOINING || client->state == CLIENT_PLAYING);
    if (type == CTP_WELCOME && client->state == CLIENT_CONNECTING) {
        takeWelcome(client, r);
    } else if (type == CTP_REFUSED) {
        char why[sizeof client->message];
        ctpGetString(r, why, sizeof why);
        end(client, r->failed ? "The host did not let you join" : why);
    } else if (type == CTP_CLOSED) {
        end(client, "The host has ended the game");
    } else if (type == CTP_CHANGES && joined) {
        takeChanges(client, table, r, events);
    } else if (type == CTP_ANSWER && joined) {
        takeAnswer(client, table, r, events);
    } else if (type == CTP_RESTARTED && joined) {
        takeRestart(client, table, r, events);
    } else if (type == CTP_PLAYERS_ARE) {
        takePlayers(client, r, events);
    }
    if (r->failed)
        end(client, "The host sent something that this version does not know");
}

// --- Sending ---

static void sendChanges(Client *client, Table *table)
{
    if (ctpDiff(client->sent, table, NULL, NULL, NULL, NULL) == 0) {
        *client->known = *client->sent = *table; // the hands may have changed
        return;
    }
    if (linkTime() - client->edited < EDIT_INTERVAL)
        return;
    CtpPlayer player = profileOf(table, "");
    CtpWriter w = begin(client);
    ctpPut(&w, ++client->number, 4);
    ctpPut(&w, client->version, 4);
    ctpPut(&w, player.held, 2);
    ctpDiff(client->sent, table, &w, client->pack, &client->out, &client->touched);
    linkSend(&client->link, CTP_EDIT, &w);
    *client->sent = *table;
    client->waiting = true;
    client->edited = linkTime();
}

void clientRestart(Client *client)
{
    linkSendEmpty(&client->link, CTP_RESTART);
}

unsigned clientUpdate(Client *client, Table *table, const char *name, bool hold)
{
    unsigned events = 0;
    if (client->state == CLIENT_CLOSED)
        return 0;
    uint32_t now = linkTime();
    if (now - client->updated > PING_INTERVAL) // this console was busy, so the host had nothing to answer
        client->link.heard = now;
    client->updated = now;
    linkUpdate(&client->link);
    int type = 0;
    CtpReader r;
    while (client->state != CLIENT_CLOSED && (type = linkReceive(&client->link, &r)) > 0) {
        handle(client, table, type, &r, &events);
        if (client->state == CLIENT_WELCOMED)
            return events;
    }
    now = linkTime(); // no earlier than when the host was last heard
    if (client->state == CLIENT_CONNECTING && (type < 0 || now - client->started > CONNECT_TIME))
        end(client, "Could not connect. Is the game still hosted, on the same network?");
    else if (type < 0 || now - client->link.heard > SILENCE)
        end(client, "The connection to the host was lost");
    if (client->state != CLIENT_PLAYING)
        return events;

    if (!client->waiting && !hold)
        sendChanges(client, table);
    CtpPlayer player = profileOf(table, name);
    if (!hold && !samePlayer(&player, &client->profile))
        sendProfile(client, CTP_PROFILE, &player);
    if (now - client->link.spoken > PING_INTERVAL)
        linkSendEmpty(&client->link, CTP_PING);
    linkUpdate(&client->link);
    return events;
}
