// SPDX-License-Identifier: MIT
//
// The table of a multiplayer game as everybody sees it, on the console of the player who hosts. It takes changes
// from the players, that one included, and tells them to the others. Hands stay with their players.

#pragma once

#include "link.h"

typedef struct Server Server;

// The game must stay open. Returns NULL if there is not enough memory.
Server *serverOpen(const Game *game, const TableLayout *layout);
void serverClose(Server *server); // tells the players

// Lets others join over the network. Returns false if that is not possible.
bool serverListen(Server *server, uint16_t port);

// Adds a player over a link that is already open; the server takes it over. For the player who hosts, connect the
// other end of a pair first.
void serverAdd(Server *server, Link link);
void serverPair(Server *server, Link *link); // connects this link to the server, within the app

void serverUpdate(Server *server); // call often
const Table *serverTable(const Server *server);
