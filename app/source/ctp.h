// SPDX-License-Identifier: MIT
//
// The CGS Table Protocol (protocol/README.md): how tables and the changes to them are written. Standard C
// only, so it can also be tested on a PC.

#pragma once

#include "table.h"

#define CTP_VERSION 2
#define CTP_PORT 17777 // TCP for games, UDP to find them
#define CTP_PLAYERS 10
#define CTP_HEADER 4            // bytes: the type, and the length of what follows
#define CTP_MAX_FRAME (128 << 10) // with its header
#define CTP_NAME 32             // of a player
#define CTP_ID_SHIFT 20         // ids start with the number of the connection that made them

typedef enum {
    // To the server
    CTP_HELLO = 1, CTP_JOIN, CTP_PROFILE, CTP_EDIT, CTP_RESTART, CTP_PING,
    // From the server
    CTP_WELCOME = 65, CTP_REFUSED, CTP_CHANGES, CTP_ANSWER, CTP_PLAYERS_ARE, CTP_RESTARTED, CTP_PONG, CTP_CLOSED,
} CtpType;

// --- Bytes ---

typedef struct {
    uint8_t *data;
    size_t length, capacity;
    bool failed; // it did not fit
} CtpWriter;

typedef struct {
    const uint8_t *at, *end;
    bool failed; // it ended too early, or makes no sense
} CtpReader;

void ctpPut(CtpWriter *w, uint32_t value, int bytes);
void ctpPutFloat(CtpWriter *w, float value);
void ctpPutString(CtpWriter *w, const char *text);
uint32_t ctpGet(CtpReader *r, int bytes);
float ctpGetFloat(CtpReader *r, float limit);
void ctpGetString(CtpReader *r, char *text, size_t size); // cuts it off if it is too long

// --- Players ---

typedef struct {
    uint8_t seat; // counted from 1. It is also what tells players apart
    char name[CTP_NAME];
    int32_t points;
    uint16_t hand; // cards in the one that is shown
    uint16_t held; // in all hands
    uint32_t deck; // id of the stack the player deals from, or 0
} CtpPlayer;

void ctpPutPlayer(CtpWriter *w, const CtpPlayer *player); // all but the seat
void ctpGetPlayer(CtpReader *r, CtpPlayer *player);

// --- Cards ---

// The cards of a pack by id. Must be closed before the pack.
typedef struct {
    const Pack *pack;
    uint32_t *order; // cards, sorted by id
} CtpIndex;

bool ctpIndexOpen(CtpIndex *index, const Pack *pack);
void ctpIndexClose(CtpIndex *index);

// The numbers that one direction of a connection uses for cards: each gets the next one when it is first sent.
typedef struct {
    uint16_t *numbers; // by card, plus 1; only for sending
    uint32_t *cards;   // by number; only for receiving
    int count;
} CtpCards;

bool ctpCardsOpen(CtpCards *cards, const Pack *pack, bool sending);
void ctpCardsClose(CtpCards *cards);

// --- Changes ---

typedef enum { CHANGE_NONE, CHANGE_STACK, CHANGE_STACK_GONE, CHANGE_ITEM, CHANGE_ITEM_GONE, CHANGE_BOARDS } CtpKind;
enum { PART_PLACE = 1, PART_LOOK = 2, PART_CARDS = 4, PART_ORDER = 8, PART_ALL = 15 }; // of a stack

typedef struct {
    CtpKind kind;
    uint32_t id;
    unsigned parts;
    TableStack stack;
    char name[TABLE_NAME];
    uint32_t below; // the id of the stack just underneath, or 0
    TableItem item;
    uint32_t boards;
    int count;
    TableCard cards[TABLE_MAX_CARDS]; // from the top; only card, and faceUp of the first
} CtpChange;

// What a list of changes touches, and where stacks went. Big enough for any.
#define CTP_MAX_TOUCHED (2 * TABLE_MAX_CARDS + 2 * TABLE_MAX_ITEMS)
typedef struct {
    int count, moveCount;
    uint32_t ids[CTP_MAX_TOUCHED];
    struct { uint32_t id, below; } moves[TABLE_MAX_CARDS];
} CtpTouched;

// Writes what makes one table into the other, without the hands. Returns the number of changes. The cards may
// be NULL to only count, and so may touched.
int ctpDiff(const Table *from, const Table *to, CtpWriter *w, const Pack *pack, CtpCards *cards, CtpTouched *touched);

// Reads the next change. Its kind is CHANGE_NONE at the end, or if the reader failed.
void ctpGetChange(CtpReader *r, CtpChange *change, const CtpIndex *index, CtpCards *cards, int zoneCount);

// Returns false if it does not fit the table. Call tableArrange() after the last one.
bool ctpApply(Table *table, const CtpChange *change, uint32_t version);

// Whether a stack, die or counter is the same in both tables, or in neither.
bool ctpSame(const Table *a, const Table *b, uint32_t id);
