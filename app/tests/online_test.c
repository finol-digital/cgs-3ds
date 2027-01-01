// SPDX-License-Identifier: MIT
//
// Tests multiplayer on a PC with a real pack: ctp.c, link.c, server.c and client.c.
//   cc -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -o online_test app/tests/online_test.c
//      app/source/{ctp,link,server,client,table,text,pack}.c -lm
//   ./online_test packs/Standard-Playing-Cards.cgspack
// It uses CTP_PORT.

#include "../source/client.h"
#include "../source/server.h"

#include <arpa/inet.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(condition)                                                            \
    do {                                                                            \
        if (!(condition)) {                                                         \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1);                                                                \
        }                                                                           \
    } while (0)

#define PLAYERS 4
#define DECK 52

static Game s_game;
static const GameZone s_zones[] = {
    {.kind = ZONE_ROW, .x = 0, .y = -12, .width = 20, .height = 4, .face = FACE_UP},
    {.kind = ZONE_COLUMN, .x = 15, .y = 0, .width = 3, .height = 12, .rotation = 180, .cardRotation = 90},
};
static const TableLayout s_layout = {.cardWidth = 2.5f, .cardHeight = 3.5f, .matWidth = 36, .matHeight = 36,
                                     .gridX = 0.5f, .gridY = 0.5f, .zones = s_zones, .zoneCount = 2};

typedef struct {
    Client client;
    Table table;
    unsigned events; // all since they were last looked at
    bool hold;
} Player;

static Player s_players[CTP_PLAYERS + 1];
static uint64_t s_random = 7;

static int below(int limit)
{
    s_random = s_random * 6364136223846793005u + 1442695040888963407u;
    return (s_random >> 33) % limit;
}

static void updatePlayer(Player *player)
{
    ClientState before = player->client.state;
    Table *table = before == CLIENT_CONNECTING ? NULL : &player->table;
    char name[16];
    snprintf(name, sizeof name, "Player %d", (int)(player - s_players));
    player->events |= clientUpdate(&player->client, table, name, player->hold);
    if (player->client.state == CLIENT_WELCOMED) {
        CHECK(strcmp(player->client.gameId, s_game.id) == 0);
        tableClear(&player->table, &s_layout, player - s_players);
        player->table.layout.rowStep = 0.2f * (player - s_players + 1); // everybody has other settings
        clientJoin(&player->client, &s_game, &player->table, name);
    }
}

// Until everything has arrived everywhere
static void settle(Server *server, int count)
{
    for (int round = 0; round < 120; round++) {
        serverUpdate(server);
        for (int i = 0; i < count; i++)
            updatePlayer(&s_players[i]);
        usleep(2000);
    }
}

static int cardsOf(const Table *table, bool hands)
{
    int count = 0;
    for (int i = 0; i < table->stackCount && !hands; i++)
        count += table->stacks[i].count;
    for (int i = 0; i < table->handCount && hands; i++)
        count += table->hands[i].count;
    return count;
}

static void checkSame(const Server *server, int count)
{
    const Table *table = serverTable(server);
    for (int i = 0; i < count; i++) {
        const Player *player = &s_players[i];
        if (player->client.state != CLIENT_PLAYING)
            printf("player %d: %s\n", i, player->client.message);
        CHECK(player->client.state == CLIENT_PLAYING);
        CHECK(ctpDiff(table, &player->table, NULL, NULL, NULL, NULL) == 0);
        CHECK(ctpDiff(table, player->client.known, NULL, NULL, NULL, NULL) == 0);
        CHECK(cardsOf(&player->table, false) + cardsOf(&player->table, true) == player->table.cardCount);
        for (int j = 0; j < table->stackCount; j++)
            CHECK(table->stacks[j].id == player->table.stacks[j].id);
        for (int j = 0; j < player->client.playerCount; j++) {
            const CtpPlayer *known = &player->client.players[j], *is = NULL;
            for (int k = 0; k < count; k++)
                if (s_players[k].client.seat == known->seat)
                    is = &s_players[k].client.profile;
            CHECK(is && strcmp(is->name, known->name) == 0 && is->points == known->points && is->held == known->held);
        }
    }
}

// Something a player can do
static void act(Player *player)
{
    Table *table = &player->table;
    TablePlace to = {.kind = ON_TABLE, .x = below(30) - 15, .y = below(30) - 15};
    int stack = table->stackCount > 0 ? below(table->stackCount) : -1, zone = below(2);
    TableHand *hand = &table->hands[table->currentHand];
    if (table->itemCount > 0 && below(6) == 0) {
        int item = below(table->itemCount);
        if (table->items[item].sides)
            tableRoll(table, item);
        else
            tableSetValue(table, item, table->items[item].value + 1);
        tableMoveItem(table, below(table->itemCount), to.x, to.y);
        tableRotateItem(table, below(table->itemCount), below(700) - 350);
        if (below(20) == 0)
            tableRemoveItem(table, item);
        return;
    }
    if (hand->count > 0 && below(3) == 0) {
        TablePlace from = {.kind = IN_HAND, .index = table->currentHand, .position = below(hand->count)};
        switch (below(3)) {
        case 0: tableDrop(table, tableMove(table, from, to).index); break;
        case 1: tableMove(table, from, (TablePlace){.kind = IN_ZONE, .index = zone, .position = below(4) - 1}); break;
        case 2:
            if (stack >= 0 && table->stacks[stack].zone < 0)
                tableMove(table, from, (TablePlace){.index = stack, .position = below(table->stacks[stack].count + 1)});
            break;
        }
        return;
    }
    if (stack < 0)
        return;
    switch (below(10)) {
    case 0: tableShuffle(table, stack); break;
    case 1: tableFlipTop(table, stack); break;
    case 2: tableFlipAll(table, stack); break;
    case 3: tableRotate(table, stack, 90); break;
    case 4: tableDeal(table, stack, table->currentHand, 1 + below(3)); break;
    case 5: tableDrop(table, tableSplitTop(table, stack)); break;
    case 6: {
        int moved = tableRaise(table, stack);
        table->stacks[moved].x = to.x;
        table->stacks[moved].y = to.y;
        tableDrop(table, moved);
        break;
    }
    case 7: tableMove(table, (TablePlace){.index = stack}, (TablePlace){.kind = IN_ZONE, .index = zone, .position = below(4)}); break;
    case 8: {
        int target = below(table->stackCount);
        if (target != stack && table->stacks[target].zone < 0)
            tableStackOn(table, stack, target);
        break;
    }
    case 9: tableAddItem(table, below(2) * 6, 1, below(TABLE_COLORS), to.x, to.y); break;
    }
    tableArrange(table);
}

static void addDeck(Player *player)
{
    uint32_t cards[DECK];
    for (int i = 0; i < DECK; i++)
        cards[i] = below(s_game.pack.cardCount);
    int stack = tableAddCards(&player->table, cards, DECK, false, player->client.seat * 3 - 9, 0);
    CHECK(stack >= 0);
    char name[16];
    snprintf(name, sizeof name, "Deck %d", player->client.seat);
    tableSetName(&player->table, stack, name);
    player->table.deck = player->table.stacks[stack].id;
}

// Everybody does things at the same time. No card may get lost or be doubled.
static void testChaos(Server *server, int count, int rounds)
{
    int undone = 0, total = 0;
    for (int i = 0; i < count; i++)
        addDeck(&s_players[i]);
    settle(server, count);
    checkSame(server, count);
    for (int round = 0; round < rounds; round++) {
        for (int i = 0; i < count; i++) {
            Player *player = &s_players[i];
            if (below(4) == 0)
                act(player);
            player->hold = below(5) == 0;
            if (below(3) > 0)
                updatePlayer(player);
            undone += (player->events & CLIENT_UNDONE) != 0;
            player->events = 0;
        }
        if (below(3) > 0)
            serverUpdate(server);
        usleep(1000);
        if (round % 500 == 499) {
            for (int i = 0; i < count; i++)
                s_players[i].hold = false;
            settle(server, count);
            checkSame(server, count);
            total = cardsOf(serverTable(server), false);
            for (int i = 0; i < count; i++)
                total += cardsOf(&s_players[i].table, true);
            CHECK(total == count * DECK);
        }
    }
    printf("chaos: ok, %d times somebody was too late, %d stacks\n", undone, serverTable(server)->stackCount);
}

static void clearEvents(int count)
{
    for (int i = 0; i < count; i++)
        s_players[i].events = 0;
}

static void testRules(Server *server)
{
    Player *a = &s_players[0], *b = &s_players[1];
    settle(server, PLAYERS);
    clearEvents(PLAYERS);

    // Two players take the same card. The first one gets it.
    int deck = tableFind(&a->table, a->table.deck);
    if (deck < 0) {
        addDeck(a);
        settle(server, PLAYERS);
        deck = tableFind(&a->table, a->table.deck);
    }
    uint32_t id = a->table.deck;
    int handA = cardsOf(&a->table, true), handB = cardsOf(&b->table, true);
    int before = a->table.stacks[deck].count;
    tableDeal(&a->table, deck, 0, 1);
    tableDeal(&b->table, tableFind(&b->table, id), 0, 1);
    updatePlayer(a);
    updatePlayer(b);
    settle(server, PLAYERS);
    CHECK(cardsOf(&a->table, true) == handA + 1 && cardsOf(&b->table, true) == handB);
    CHECK(!(a->events & CLIENT_UNDONE) && (b->events & CLIENT_UNDONE));
    CHECK(serverTable(server)->stacks[tableFind(serverTable(server), id)].count == before - 1);
    checkSame(server, PLAYERS);
    clearEvents(PLAYERS);

    // Nobody can change what somebody else is moving. What is held back is not seen.
    a->table.stacks[tableFind(&a->table, id)].holder = a->client.seat;
    settle(server, PLAYERS);
    CHECK(b->table.stacks[tableFind(&b->table, id)].holder == a->client.seat);
    tableShuffle(&b->table, tableFind(&b->table, id));
    settle(server, PLAYERS);
    CHECK((b->events & CLIENT_UNDONE) && !(a->events & CLIENT_UNDONE));
    a->table.stacks[tableFind(&a->table, id)].holder = 0;
    a->hold = true;
    settle(server, PLAYERS);
    CHECK(b->table.stacks[tableFind(&b->table, id)].holder == a->client.seat);
    a->hold = false;
    settle(server, PLAYERS);
    CHECK(b->table.stacks[tableFind(&b->table, id)].holder == 0);
    checkSame(server, PLAYERS);

    // A player who leaves lets go of things.
    Player *last = &s_players[PLAYERS - 1];
    last->table.stacks[tableFind(&last->table, id)].holder = last->client.seat;
    settle(server, PLAYERS);
    CHECK(a->table.stacks[tableFind(&a->table, id)].holder == last->client.seat);
    clientClose(&last->client);
    settle(server, PLAYERS - 1);
    CHECK(a->table.stacks[tableFind(&a->table, id)].holder == 0 && a->client.playerCount == PLAYERS - 1);
    checkSame(server, PLAYERS - 1);

    // Restarting, while a change is on its way
    clearEvents(PLAYERS);
    tableShuffle(&a->table, tableFind(&a->table, id));
    updatePlayer(a);
    clientRestart(&b->client);
    updatePlayer(b);
    settle(server, PLAYERS - 1);
    for (int i = 0; i < PLAYERS - 1; i++) {
        CHECK((s_players[i].events & CLIENT_RESTARTED) && s_players[i].client.restartedBy == b->client.seat);
        CHECK(s_players[i].table.cardCount == 0 && s_players[i].table.itemCount == 0);
    }
    checkSame(server, PLAYERS - 1);

    // The table can be filled, but not more than that.
    clearEvents(PLAYERS);
    static uint32_t cards[TABLE_MAX_CARDS];
    CHECK(tableAddCards(&b->table, cards, TABLE_MAX_CARDS - 10, true, 0, 0) >= 0);
    settle(server, PLAYERS - 1);
    CHECK(serverTable(server)->cardCount == TABLE_MAX_CARDS - 10 && b->events == (CLIENT_PLAYERS & b->events));
    tableDeal(&b->table, 0, 0, 20);
    settle(server, PLAYERS - 1);
    CHECK(cardsOf(&b->table, true) == 20 && a->table.cardCount == TABLE_MAX_CARDS - 30);
    CHECK(tableAddCards(&a->table, cards, 25, true, 5, 5) >= 0); // it has room itself, but not with that hand
    settle(server, PLAYERS - 1);
    CHECK((a->events & CLIENT_UNDONE) && a->table.cardCount == TABLE_MAX_CARDS - 30);
    checkSame(server, PLAYERS - 1);
    clientRestart(&a->client);
    settle(server, PLAYERS - 1);
    printf("rules: ok\n");
}

// Whatever is sent, the server must not fail.
static void testDamage(Server *server)
{
    addDeck(&s_players[0]);
    settle(server, PLAYERS - 1);
    for (int i = 0; i < 3000; i++) {
        Player *player = &s_players[PLAYERS];
        memset(player, 0, sizeof *player);
        serverPair(server, &player->client.link);
        clientStart(&player->client);
        serverUpdate(server);
        updatePlayer(player);
        serverUpdate(server);
        updatePlayer(player);
        CHECK(player->client.state == CLIENT_PLAYING);
        addDeck(player);
        act(player);
        // Damages what is on its way to the server, but not the lengths of frames.
        updatePlayer(player);
        LinkBuffer *sent = &player->client.link.other->in;
        for (int d = 1 + below(3); d > 0 && sent->end - sent->start > CTP_HEADER; d--)
            sent->data[sent->start + CTP_HEADER + below(i % 2 ? 40 : sent->end - sent->start - CTP_HEADER)] = below(256);
        serverUpdate(server);
        clientClose(&player->client);
        serverUpdate(server);
        clientRestart(&s_players[0].client);
        serverUpdate(server);
        for (int j = 0; j < PLAYERS - 1; j++)
            updatePlayer(&s_players[j]);
    }
    settle(server, PLAYERS - 1);
    checkSame(server, PLAYERS - 1);
    printf("damage: ok\n");
}

static void testDamagedAnswers(void)
{
    static uint8_t bytes[4096];
    CtpIndex index;
    CtpCards cards;
    CHECK(ctpIndexOpen(&index, &s_game.pack) && ctpCardsOpen(&cards, &s_game.pack, false));
    static CtpChange change;
    static Table table;
    tableClear(&table, &s_layout, 1);
    for (int i = 0; i < 200000; i++) {
        size_t length = below(200);
        for (size_t j = 0; j < length; j++)
            bytes[j] = below(4) ? below(8) : below(256);
        CtpReader r = {.at = bytes, .end = bytes + length};
        for (;;) {
            ctpGetChange(&r, &change, &index, &cards, 2);
            if (change.kind == CHANGE_NONE)
                break;
            ctpApply(&table, &change, 1);
        }
        tableArrange(&table);
    }
    ctpCardsClose(&cards);
    ctpIndexClose(&index);
}

static void testFull(Server *server)
{
    static Client extra[CTP_PLAYERS];
    int joined = PLAYERS - 1;
    for (int i = joined; i <= CTP_PLAYERS; i++) {
        Client *client = &extra[i - joined];
        memset(client, 0, sizeof *client);
        CHECK(linkConnect(&client->link, inet_addr("127.0.0.1"), CTP_PORT));
        clientStart(client);
        for (int round = 0; round < 100 && client->state == CLIENT_CONNECTING; round++) {
            serverUpdate(server);
            clientUpdate(client, NULL, "", false);
            usleep(1000);
        }
        CHECK(client->state == (i < CTP_PLAYERS ? CLIENT_WELCOMED : CLIENT_CLOSED));
        if (i == CTP_PLAYERS)
            CHECK(strcmp(client->message, "This game is full") == 0);
    }
    for (int i = joined; i <= CTP_PLAYERS; i++)
        clientClose(&extra[i - joined]);
    settle(server, joined);
    printf("full: ok\n");
}

static void testFinding(Server *server)
{
    int socket = lanOpen(0);
    LanGame found = {0};
    bool heard = false;
    CHECK(socket >= 0);
    for (int i = 0; i < 200 && !heard; i++) {
        if (i % 50 == 0)
            lanAsk(socket);
        serverUpdate(server);
        heard = lanHear(socket, &found);
        usleep(1000);
    }
    linkCloseSocket(socket);
    if (!heard) {
        printf("finding: skipped, no answer to a broadcast here\n");
        return;
    }
    CHECK(strcmp(found.gameId, s_game.id) == 0 && strcmp(found.hostName, "Player 0") == 0);
    CHECK(found.port == CTP_PORT && found.players == PLAYERS - 1 && found.maxPlayers == CTP_PLAYERS);
    printf("finding: ok\n");
}

// The example of protocol/README.md
static void testExample(void)
{
    static Table from, to;
    uint8_t bytes[256];
    CtpCards cards;
    CtpWriter w = {.data = bytes, .capacity = sizeof bytes};
    const uint32_t card = 0;
    tableClear(&from, &s_layout, 0);
    tableClear(&to, &s_layout, 0);
    to.nextId = 1 << CTP_ID_SHIFT;
    CHECK(tableAddCards(&to, &card, 1, true, 1, -2) == 0);
    tableSetName(&to, 0, "Pile");
    CHECK(ctpCardsOpen(&cards, &s_game.pack, true));
    CHECK(ctpDiff(&from, &to, &w, &s_game.pack, &cards, NULL) == 1 && !w.failed);
    printf("example:");
    for (size_t i = 0; i < w.length; i++)
        printf(" %02x", bytes[i]);
    printf("  (card id %s)\n", packString(&s_game.pack, s_game.pack.cards[0].id));
    const uint8_t expected[] = {1, 1, 0, 0x10, 0, 15, 0, 0, 0x80, 0x3F, 0, 0, 0, 0xC0, 0, 0, 0, 0,
                                0xFF, 0, 0, 4, 'P', 'i', 'l', 'e', 1, 0, 0xFF, 0xFF};
    CHECK(memcmp(bytes, expected, sizeof expected) == 0);
    ctpCardsClose(&cards);
}

int main(int argc, char **argv)
{
    if (argc < 2 || packOpen(&s_game.pack, argv[1])) {
        fprintf(stderr, "Usage: online_test <pack>\n");
        return 1;
    }
    strcpy(s_game.id, "Test@example.com");
    strcpy(s_game.originalName, "Test");
    testExample();
    testDamagedAnswers();

    Server *server = serverOpen(&s_game, &s_layout);
    CHECK(server && serverListen(server, CTP_PORT));
    for (int i = 0; i < PLAYERS; i++) {
        if (i == 0)
            serverPair(server, &s_players[i].client.link);
        else
            CHECK(linkConnect(&s_players[i].client.link, inet_addr("127.0.0.1"), CTP_PORT));
        clientStart(&s_players[i].client);
        settle(server, i + 1);
        if (!(s_players[i].events & CLIENT_STARTED))
            printf("player %d: %d %s\n", i, s_players[i].client.state, s_players[i].client.message);
        CHECK(s_players[i].client.seat == i + 1 && (s_players[i].events & CLIENT_STARTED));
    }
    testChaos(server, PLAYERS, argc > 2 ? atoi(argv[2]) : 5000);
    testRules(server);
    testFinding(server);
    testDamage(server);
    testFull(server);

    // The host ends the game.
    serverClose(server);
    for (int i = 0; i < PLAYERS - 1; i++) {
        updatePlayer(&s_players[i]);
        CHECK(s_players[i].client.state == CLIENT_CLOSED);
        CHECK(strcmp(s_players[i].client.message, "The host has ended the game") == 0);
        clientClose(&s_players[i].client);
    }
    packClose(&s_game.pack);
    printf("online: ok\n");
}
