// SPDX-License-Identifier: MIT
//
// A player's side of a multiplayer game. The player changes a table right away, as if playing alone. This sends the
// changes to the server and brings in those of others. If somebody else was faster, the table goes back to how
// everybody sees it.

#pragma once

#include "link.h"

typedef enum {
    CLIENT_CONNECTING,
    CLIENT_WELCOMED, // the game is known, and clientJoin() is next
    CLIENT_JOINING,
    CLIENT_PLAYING,
    CLIENT_CLOSED, // message says why
} ClientState;

// What has happened, as bits
enum {
    CLIENT_STARTED = 1,   // the table is there
    CLIENT_RESTARTED = 2, // by a player; the table is empty now
    CLIENT_UNDONE = 4,    // somebody else was faster, so the last changes are gone
    CLIENT_CHANGED = 8,   // by somebody else
    CLIENT_PLAYERS = 16,  // joined, left or have other values
};

typedef struct {
    ClientState state;
    char message[128];
    Link link;
    int seat; // counted from 1
    char gameId[GAME_ID], gameName[GAME_TEXT];
    int playerCount, restartedBy; // the latter a seat
    CtpPlayer players[CTP_PLAYERS]; // by seat, including this one

    // Called before a change by somebody else, if it is set
    void (*onChange)(const Table *table, const CtpChange *change);

    const Pack *pack;
    CtpIndex index;
    CtpCards in, out;
    Table *known;       // as on the server
    Table *sent;        // the same, with the changes that were sent but not answered yet
    uint32_t firstId, version, number;
    uint32_t started, edited, updated; // times
    bool waiting; // for an answer
    bool dropped; // what was sent no longer fits, so it is not shown while waiting
    CtpTouched touched; // by what was sent
    CtpPlayer profile;  // as it was last sent
    CtpChange change;
    uint8_t frame[CTP_MAX_FRAME];
} Client;

void clientStart(Client *client); // once its link is open
void clientClose(Client *client);

// The table must be empty, and have the layout to use. Only its shared part is of interest to others.
void clientJoin(Client *client, const Game *game, Table *table, const char *name);

// Call every frame with the player's table. If it is held, changes to it are not told to others yet. Returns
// what has happened.
unsigned clientUpdate(Client *client, Table *table, const char *name, bool hold);

void clientRestart(Client *client); // for all players
const CtpPlayer *clientPlayer(const Client *client, int seat); // or NULL
