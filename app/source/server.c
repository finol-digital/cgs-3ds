// SPDX-License-Identifier: MIT

#include "server.h"

#include <stdlib.h>
#include <string.h>

#define SILENCE 120000 // milliseconds until a player is given up; the console's keyboard makes them silent
#define MAX_CONNECTIONS (1 << (32 - CTP_ID_SHIFT))
#define MAX_FRAMES 32 // of one player at a time

typedef struct {
    enum { FREE, GREETING, WELCOMED, JOINED } state;
    Link link;
    CtpPlayer player;
    uint32_t number; // of the connection, which ids start with
    CtpCards in, out;
} Guest;

struct Server {
    const Game *game;
    CtpIndex index;
    Table table, sent; // now, and as it was last told to the players
    uint32_t version;  // counts changes
    uint32_t restarted; // the version of the last restart
    uint32_t connections;
    int listener, finder;
    uint16_t port;
    Guest guests[CTP_PLAYERS];
    CtpChange change;
    uint8_t frame[CTP_MAX_FRAME];
};

static CtpWriter begin(Server *server)
{
    return (CtpWriter){.data = server->frame, .length = CTP_HEADER, .capacity = sizeof server->frame};
}

Server *serverOpen(const Game *game, const TableLayout *layout)
{
    Server *server = calloc(1, sizeof *server);
    if (!server)
        return NULL;
    server->game = game;
    server->listener = server->finder = -1;
    if (!ctpIndexOpen(&server->index, &game->pack)) {
        free(server);
        return NULL;
    }
    tableClear(&server->table, layout, 0);
    server->sent = server->table;
    server->version = 1;
    return server;
}

const Table *serverTable(const Server *server)
{
    return &server->table;
}

// --- Telling the players ---

static void tellPlayers(Server *server)
{
    CtpWriter w = begin(server);
    int count = 0;
    for (int i = 0; i < CTP_PLAYERS; i++)
        count += server->guests[i].state == JOINED;
    ctpPut(&w, count, 1);
    for (int i = 0; i < CTP_PLAYERS; i++)
        if (server->guests[i].state == JOINED) {
            ctpPut(&w, server->guests[i].player.seat, 1);
            ctpPutPlayer(&w, &server->guests[i].player);
        }
    for (int i = 0; i < CTP_PLAYERS; i++)
        if (server->guests[i].state == JOINED)
            linkSend(&server->guests[i].link, CTP_PLAYERS_ARE, &w);
}

static void tellChanges(Server *server, Guest *guest, const Table *from)
{
    CtpWriter w = begin(server);
    ctpPut(&w, server->version, 4);
    ctpDiff(from, &server->table, &w, &server->game->pack, &guest->out, NULL);
    linkSend(&guest->link, CTP_CHANGES, &w);
}

// Tells all but the one who made the changes.
static void publish(Server *server, const Guest *except)
{
    for (int i = 0; i < CTP_PLAYERS; i++)
        if (server->guests[i].state == JOINED && &server->guests[i] != except)
            tellChanges(server, &server->guests[i], &server->sent);
    server->sent = server->table;
}

// --- Players ---

static void leave(Server *server, Guest *guest)
{
    bool joined = guest->state == JOINED, holding = false;
    linkClose(&guest->link);
    ctpCardsClose(&guest->in);
    ctpCardsClose(&guest->out);
    guest->state = FREE;
    if (!joined)
        return;
    // Lets go of what the player was moving.
    Table *table = &server->table;
    for (int i = 0; i < table->stackCount; i++)
        if (table->stacks[i].holder == guest->player.seat) {
            table->stacks[i].holder = 0;
            table->stacks[i].version = server->version + 1;
            holding = true;
        }
    for (int i = 0; i < table->itemCount; i++)
        if (table->items[i].holder == guest->player.seat) {
            table->items[i].holder = 0;
            table->items[i].version = server->version + 1;
            holding = true;
        }
    if (holding) {
        server->version++;
        publish(server, NULL);
    }
    tellPlayers(server);
}

static void refuse(Server *server, Link *link, const char *why)
{
    CtpWriter w = begin(server);
    ctpPutString(&w, why);
    linkSend(link, CTP_REFUSED, &w);
    linkUpdate(link);
}

static Guest *addGuest(Server *server)
{
    for (int i = 0; i < CTP_PLAYERS; i++) {
        Guest *guest = &server->guests[i];
        if (guest->state != FREE || server->connections + 1 >= MAX_CONNECTIONS)
            continue;
        memset(guest, 0, sizeof *guest);
        guest->state = GREETING;
        guest->player.seat = i + 1;
        guest->number = ++server->connections;
        return guest;
    }
    return NULL;
}

void serverAdd(Server *server, Link link)
{
    Guest *guest = addGuest(server);
    if (guest) {
        guest->link = link;
        return;
    }
    refuse(server, &link, "This game is full");
    linkClose(&link);
}

void serverPair(Server *server, Link *link)
{
    Guest *guest = addGuest(server);
    if (guest)
        linkPair(&guest->link, link);
}

static void welcome(Server *server, Guest *guest, CtpReader *r)
{
    if (ctpGet(r, 1) != CTP_VERSION || r->failed) {
        refuse(server, &guest->link, "The host has another version of the app");
        leave(server, guest);
        return;
    }
    CtpWriter w = begin(server);
    ctpPut(&w, CTP_VERSION, 1);
    ctpPut(&w, guest->player.seat, 1);
    ctpPut(&w, guest->number << CTP_ID_SHIFT, 4);
    ctpPutString(&w, server->game->id);
    ctpPutString(&w, server->game->originalName);
    linkSend(&guest->link, CTP_WELCOME, &w);
    guest->state = WELCOMED;
}

static void join(Server *server, Guest *guest, CtpReader *r)
{
    ctpGetPlayer(r, &guest->player);
    if (r->failed || !ctpCardsOpen(&guest->in, &server->game->pack, false) ||
        !ctpCardsOpen(&guest->out, &server->game->pack, true)) {
        leave(server, guest);
        return;
    }
    guest->state = JOINED;
    tellPlayers(server);
    static Table empty;
    tableClear(&empty, &server->table.layout, 0);
    tellChanges(server, guest, &empty);
}

// --- Changes ---

// Whether nobody else has changed or is moving what the player wants to change.
static bool isAllowed(const Server *server, const Guest *guest, const CtpChange *change, uint32_t seen)
{
    if (change->kind == CHANGE_BOARDS)
        return true;
    const Table *table = &server->table;
    int stack = tableFind(table, change->id), item = tableFindItem(table, change->id);
    int holder = change->kind == CHANGE_STACK ? change->stack.holder : change->kind == CHANGE_ITEM ? change->item.holder : 0;
    if (holder != 0 && holder != guest->player.seat && (change->kind == CHANGE_ITEM || (change->parts & PART_LOOK)))
        return false;
    if (stack < 0 && item < 0) // a new one
        return change->id >> CTP_ID_SHIFT == guest->number;
    uint32_t version = stack >= 0 ? table->stacks[stack].version : table->items[item].version;
    holder = stack >= 0 ? table->stacks[stack].holder : table->items[item].holder;
    return version <= seen && (holder == 0 || holder == guest->player.seat);
}

static bool fits(const Server *server)
{
    int held = 0;
    for (int i = 0; i < CTP_PLAYERS; i++)
        if (server->guests[i].state == JOINED && server->guests[i].player.held > held)
            held = server->guests[i].player.held;
    // Leaves room for dice that several players add at the same time.
    return server->table.cardCount + held <= TABLE_MAX_CARDS &&
           (server->table.itemCount <= server->sent.itemCount || server->table.itemCount <= TABLE_MAX_ITEMS - CTP_PLAYERS);
}

static void edit(Server *server, Guest *guest, CtpReader *r)
{
    uint32_t number = ctpGet(r, 4), seen = ctpGet(r, 4);
    int held = ctpGet(r, 2), heldBefore = guest->player.held;
    bool allowed = seen >= server->restarted && held <= TABLE_MAX_CARDS;
    if (allowed)
        guest->player.held = held;
    for (;;) {
        // Reads all of them, even if they are not allowed, as they may introduce cards.
        ctpGetChange(r, &server->change, &server->index, &guest->in, server->table.layout.zoneCount);
        if (server->change.kind == CHANGE_NONE)
            break;
        allowed = allowed && isAllowed(server, guest, &server->change, seen) &&
                  ctpApply(&server->table, &server->change, server->version + 1);
    }
    if (r->failed) {
        server->table = server->sent;
        leave(server, guest);
        return;
    }
    if (allowed && fits(server)) {
        server->version++;
        tableArrange(&server->table);
        publish(server, guest);
    } else {
        allowed = false;
        server->table = server->sent;
        guest->player.held = heldBefore;
    }
    CtpWriter w = begin(server);
    ctpPut(&w, number, 4);
    ctpPut(&w, allowed, 1);
    ctpPut(&w, server->version, 4);
    linkSend(&guest->link, CTP_ANSWER, &w);
}

static void restart(Server *server, const Guest *guest)
{
    TableLayout layout = server->table.layout;
    tableClear(&server->table, &layout, 0);
    server->sent = server->table;
    server->restarted = ++server->version;
    for (int i = 0; i < CTP_PLAYERS; i++) {
        server->guests[i].player.held = server->guests[i].player.hand = 0;
        server->guests[i].player.deck = 0;
    }
    CtpWriter w = begin(server);
    ctpPut(&w, server->version, 4);
    ctpPut(&w, guest->player.seat, 1);
    for (int i = 0; i < CTP_PLAYERS; i++)
        if (server->guests[i].state == JOINED)
            linkSend(&server->guests[i].link, CTP_RESTARTED, &w);
    tellPlayers(server);
}

// --- Frames ---

static void handle(Server *server, Guest *guest, int type, CtpReader *r)
{
    if (type == CTP_PING) {
        linkSendEmpty(&guest->link, CTP_PONG);
    } else if (type == CTP_HELLO && guest->state == GREETING) {
        welcome(server, guest, r);
    } else if (type == CTP_JOIN && guest->state == WELCOMED) {
        join(server, guest, r);
    } else if (type == CTP_PROFILE && guest->state == JOINED) {
        ctpGetPlayer(r, &guest->player);
        if (r->failed)
            leave(server, guest);
        else
            tellPlayers(server);
    } else if (type == CTP_EDIT && guest->state == JOINED) {
        edit(server, guest, r);
    } else if (type == CTP_RESTART && guest->state == JOINED) {
        restart(server, guest);
    } else {
        leave(server, guest);
    }
}

bool serverListen(Server *server, uint16_t port)
{
    server->port = port;
    server->listener = linkListen(port);
    server->finder = lanOpen(CTP_PORT); // if this fails, others can still enter the address
    return server->listener >= 0;
}

static void answerFinders(Server *server)
{
    LanGame game = {.port = server->port, .maxPlayers = CTP_PLAYERS};
    memcpy(game.gameId, server->game->id, sizeof game.gameId);
    memcpy(game.gameName, server->game->originalName, sizeof game.gameName);
    for (int i = CTP_PLAYERS - 1; i >= 0; i--)
        if (server->guests[i].state == JOINED) {
            game.players++;
            memcpy(game.hostName, server->guests[i].player.name, sizeof game.hostName);
        }
    lanAnswer(server->finder, &game);
}

void serverUpdate(Server *server)
{
    for (int i = 0, socket; i < CTP_PLAYERS && (socket = linkAccept(server->listener)) >= 0; i++) {
        Link link;
        linkUse(&link, socket);
        serverAdd(server, link);
    }
    answerFinders(server);
    for (int i = 0; i < CTP_PLAYERS; i++) {
        Guest *guest = &server->guests[i];
        if (guest->state == FREE)
            continue;
        linkUpdate(&guest->link);
        int type = 0;
        CtpReader r;
        for (int f = 0; f < MAX_FRAMES && guest->state != FREE && (type = linkReceive(&guest->link, &r)) > 0; f++)
            handle(server, guest, type, &r);
        if (guest->state != FREE && (type < 0 || linkTime() - guest->link.heard > SILENCE))
            leave(server, guest);
    }
    for (int i = 0; i < CTP_PLAYERS; i++)
        if (server->guests[i].state != FREE)
            linkUpdate(&server->guests[i].link); // sends right away
}

void serverClose(Server *server)
{
    if (!server)
        return;
    for (int i = 0; i < CTP_PLAYERS; i++) {
        Guest *guest = &server->guests[i];
        if (guest->state == FREE)
            continue;
        linkSendEmpty(&guest->link, CTP_CLOSED);
        linkUpdate(&guest->link);
        linkClose(&guest->link);
        ctpCardsClose(&guest->in);
        ctpCardsClose(&guest->out);
    }
    linkCloseSocket(server->listener);
    linkCloseSocket(server->finder);
    ctpIndexClose(&server->index);
    free(server);
}
