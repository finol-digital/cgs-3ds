// SPDX-License-Identifier: MIT
//
// Connections that carry frames of the CGS Table Protocol: over TCP, or within the app for the player who hosts.
// Also finds games on the local network. Nothing here waits. Uses BSD sockets, so it can also be tested on a PC.

#pragma once

#include "ctp.h"

// Bytes that wait to be sent, or that were received.
typedef struct {
    uint8_t *data;
    size_t start, end, capacity;
} LinkBuffer;

typedef struct Link {
    int socket;         // or -1
    struct Link *other; // the other end within the app, or NULL
    LinkBuffer in, out;
    bool open;
    uint32_t heard, spoken; // when something last came in or went out
} Link;

uint32_t linkTime(void); // in milliseconds

// The address is in network byte order.
bool linkConnect(Link *link, uint32_t address, uint16_t port); // may fail later on
void linkUse(Link *link, int socket);                          // one that was accepted
void linkPair(Link *a, Link *b);                               // connects them to each other
void linkClose(Link *link);

// Sends a frame that starts with CTP_HEADER bytes to be filled in. Failed writers close the link, as does a peer
// that is much too slow.
void linkSend(Link *link, CtpType type, const CtpWriter *w);
void linkSendEmpty(Link *link, CtpType type);
void linkUpdate(Link *link); // sends and receives what it can

// Takes the next frame, which is valid until the next call. Returns 0 if there is none, or -1 if the link is
// closed and nothing is left. Otherwise returns its type.
int linkReceive(Link *link, CtpReader *r);

// --- Hosting ---

int linkListen(uint16_t port); // returns a socket, or -1
int linkAccept(int listener);  // returns a socket, or -1 if nobody wants to join
void linkCloseSocket(int socket);

// --- Finding games ---

typedef struct {
    uint32_t address; // in network byte order
    uint16_t port;
    char gameId[GAME_ID], gameName[GAME_TEXT], hostName[CTP_NAME];
    int players, maxPlayers;
    uint32_t heard;
} LanGame;

int lanOpen(uint16_t port); // a socket: for hosts with the port to listen on, and else 0. Returns -1 if it fails
void lanAsk(int socket);    // all hosts on the network to answer
bool lanHear(int socket, LanGame *game);          // takes the next answer
void lanAnswer(int socket, const LanGame *game);  // all who have asked
