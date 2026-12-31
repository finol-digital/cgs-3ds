// SPDX-License-Identifier: MIT
//
// A player on a PC who plays by itself, to try multiplayer with a single console or emulator:
//   cc -std=gnu11 -Wall -Wextra -o online_peer app/tests/online_peer.c
//      app/source/{ctp,link,server,client,table,text,pack}.c -lm
//   ./online_peer packs/Standard-Playing-Cards.cgspack join 192.168.0.5    joins that console, again and again
//   ./online_peer packs/Standard-Playing-Cards.cgspack host 17778          hosts a game on that port

#include "../source/client.h"
#include "../source/server.h"

#include <arpa/inet.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static Game s_game;
static Client s_client;
static Table s_table;

// The value of the first property of that name, which is good enough here.
static void readText(const char *name, char *out, size_t size)
{
    const char *found = memmem(s_game.pack.meta, s_game.pack.metaLength, name, strlen(name));
    out[0] = '\0';
    if (found)
        snprintf(out, size, "%.*s", (int)strcspn(found + strlen(name), "\""), found + strlen(name));
}

static void onChange(const Table *before, const CtpChange *change)
{
    (void)before;
    if (change->parts & PART_CARDS)
        printf("stack %x has %d cards\n", (unsigned)change->id, change->count);
}

static void start(bool host)
{
    if (!host)
        return;
    uint32_t cards[TABLE_MAX_CARDS];
    int count = s_game.pack.cardCount < 52 ? s_game.pack.cardCount : 52;
    for (int i = 0; i < count; i++)
        cards[i] = i;
    int stack = tableAddCards(&s_table, cards, count, false, 0, 0);
    tableSetName(&s_table, stack, "Peer's deck");
    tableShuffle(&s_table, stack);
    s_table.deck = s_table.stacks[stack].id;
}

// Something else every tenth of a second
static void play(int tick)
{
    static uint32_t card, die;
    const CtpPlayer *host = clientPlayer(&s_client, 1);
    if (s_client.seat != 1 && tableDeck(&s_table) < 0 && host)
        s_table.deck = host->deck;
    int deck = tableDeck(&s_table), stack = tableFind(&s_table, card), item = tableFindItem(&s_table, die);
    int step = tick % 100;
    s_table.points = tick / 10;
    if (step == 20 && deck >= 0)
        tableDeal(&s_table, deck, 0, 2);
    if (step == 30 && s_table.hands[0].count > 0) {
        TablePlace to = {.kind = ON_TABLE, .x = 3, .y = -4, .rotation = 180};
        stack = tableMove(&s_table, (TablePlace){.kind = IN_HAND}, to).index;
        card = s_table.stacks[stack].id;
    }
    if (step > 35 && step < 75 && stack >= 0) {
        s_table.stacks[stack].holder = s_client.seat;
        s_table.stacks[stack].x = 5 * cosf(step / 6.0f);
        s_table.stacks[stack].y = 3 * sinf(step / 6.0f);
    }
    if (step == 75 && stack >= 0) {
        s_table.stacks[stack].holder = 0;
        tableDrop(&s_table, stack);
    }
    if (step == 80 && item < 0)
        die = s_table.items[tableAddItem(&s_table, 6, 1, TABLE_RED, -4, -2)].id;
    else if (step == 80 || step == 90)
        tableRoll(&s_table, item);
}

int main(int count, char **arguments)
{
    static TableLayout layout = {.cardWidth = 2.5f, .cardHeight = 3.5f, .matWidth = 36, .matHeight = 36, .ownDeck = true};
    bool host = count == 4 && strcmp(arguments[2], "host") == 0;
    if (count != 4 || packOpen(&s_game.pack, arguments[1])) {
        fprintf(stderr, "How to use this is at the top of online_peer.c\n");
        return 1;
    }
    readText("\"id\":\"", s_game.id, sizeof s_game.id);
    readText("\"name\":\"", s_game.originalName, sizeof s_game.originalName);
    setvbuf(stdout, NULL, _IOLBF, 0);
    do {
        Server *server = NULL;
        memset(&s_client, 0, sizeof s_client);
        if (host) {
            server = serverOpen(&s_game, &layout);
            if (!server || !serverListen(server, atoi(arguments[3])))
                return 1;
            serverPair(server, &s_client.link);
        } else {
            linkConnect(&s_client.link, inet_addr(arguments[3]), CTP_PORT);
        }
        clientStart(&s_client);
        int tick = 0;
        for (int frame = 0; s_client.state != CLIENT_CLOSED; frame++, usleep(16000)) {
            unsigned events = clientUpdate(&s_client, &s_table, "Peer", false);
            if (server)
                serverUpdate(server);
            if (s_client.state == CLIENT_WELCOMED) {
                printf("seat %d of %s\n", s_client.seat, s_client.gameName);
                tableClear(&s_table, &layout, time(NULL));
                clientJoin(&s_client, &s_game, &s_table, "Peer");
                s_client.onChange = onChange;
            }
            if (events & (CLIENT_STARTED | CLIENT_RESTARTED)) {
                puts(events & CLIENT_STARTED ? "started" : "restarted");
                start(host);
                tick = 0;
            }
            if (events & CLIENT_UNDONE)
                puts("undone");
            for (int i = 0; (events & CLIENT_PLAYERS) && i < s_client.playerCount; i++)
                printf("%d %s: %d points, %d cards\n", s_client.players[i].seat, s_client.players[i].name,
                       (int)s_client.players[i].points, s_client.players[i].hand);
            if (s_client.state == CLIENT_PLAYING && frame % 6 == 0)
                play(tick++);
        }
        printf("closed: %s\n", s_client.message);
        clientClose(&s_client);
        serverClose(server);
        sleep(1);
    } while (!host);
    return 0;
}
