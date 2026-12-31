// SPDX-License-Identifier: MIT
//
// The network of the console, and the multiplayer game that is hosted or joined over it: at most one at a time.

#pragma once

#include "client.h"

// --- Network ---

typedef enum { NETWORK_OFF, NETWORK_CONNECTING, NETWORK_READY, NETWORK_FAILED } NetworkState;

void networkOpen(void);           // begins to connect to Wi-Fi. Keeps the console from sleeping
NetworkState networkUpdate(void); // call every frame until it is ready
void networkClose(void);
const char *networkAddress(void); // such as 192.168.0.5, or "" if there is none

// Reads an address such as 192.168.0.5, or 192.168.0.5:17777 with a port. Returns false if it is none.
bool networkParse(const char *text, uint32_t *address, uint16_t *port);

// --- Game ---

// Both connect the client, so that it is welcomed by the host at once or soon. The game must stay open while
// it is hosted. Return NULL, or a message saying why it does not work.
const char *onlineHost(const Game *game);
const char *onlineConnect(uint32_t address, uint16_t port);
void onlineLeave(void); // ends the game if it is hosted. Does nothing if there is none

Client *onlineClient(void); // or NULL if there is no game
bool onlineHosting(void);

// Call every frame, with what clientUpdate() takes; the table may be NULL until it is joined.
unsigned onlineUpdate(Table *table, bool hold);
