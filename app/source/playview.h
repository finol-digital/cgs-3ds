// SPDX-License-Identifier: MIT
//
// What the parts of the card table share: its state, and where things are on the bottom screen. play.c
// handles the input and playdraw.c draws.

#pragma once

#include "cardview.h"
#include "client.h"
#include "list.h"
#include "save.h"
#include "setup.h"

// The bottom screen, from the top: a bar with buttons, the table, a line with a tab for each hand, and the
// cards of the current one.
#define BAR_H 22
#define TABS_H 18
#define HAND_H 58
#define VIEWER_H 72 // the cards of a stack, below the bar
#define ACTIONS 7   // buttons in the bar

typedef enum { NOTHING, STACK, HAND, ITEM, VIEWED } Selected;

// The index is the id of a STACK or ITEM, and otherwise its place in the current hand or the stack that is
// viewed, from its top.
typedef struct {
    Selected place;
    u32 index;
} Selection;

// Where a touch is, or a card is let go
typedef enum { AREA_BAR, AREA_VIEWER, AREA_TABLE, AREA_TABS, AREA_HAND } Area;

typedef struct {
    Game *game;
    Table table;
    float viewX, viewY, zoom, angle; // the middle of the view on the table, and how far it is turned clockwise
    float scale;                     // pixels per inch, including the zoom
    float handW, handH;              // of a card in the hand
    bool handHidden;
    u32 viewing; // the id of the stack whose cards are shown, or 0
    float viewerScroll;
    Selection selected;
    CardView close; // of the selected card, on the top screen
    u32 rolling[TABLE_MAX_ITEMS]; // ids of the dice
    int rollCount;
    int rollFrames;
    char notice[160]; // shown until the next button or touch

    Client *client; // of the multiplayer game, or NULL
    int seat;       // in it, counted from 1, or 0

    // While dragging, the moved stack is the topmost one, and it or the die is selected.
    bool dragging;
    bool holding; // long enough to move the whole stack
    int touchX, touchY;
} Play;

extern Play g_play;

// Positions on the bottom screen, and back
void playToScreen(float x, float y, float *screenX, float *screenY);
void playToTable(float screenX, float screenY, float *x, float *y);
float playTableBottom(void); // where the tabs start
void playStackOnScreen(const TableStack *stack, float *x, float *y); // on its way there, if somebody moved it
void playItemOnScreen(const TableItem *item, float *x, float *y);
void playMoveView(float x, float y);
void playResetView(void); // to the side of the player
void playSetZoom(float zoom, float angle);
void playShow(float x, float y); // moves the view if the point is not well inside of it
void playShowSelected(void);     // moves it only as far as what is selected on the table reaches over an edge
SetupArea playVisible(void);     // the part of the table that is

Area playAreaAt(int x, int y);

// A bar in the hand or viewer that cards are laid out in
float playHandX(int index); // of the left edge
int playHandAt(float x);    // or -1
int playHandGap(float x);   // the index that a card dropped there gets
float playViewerStep(void);
float playViewerX(int index);
float playViewerWidth(void); // how far it can scroll
int playViewerAt(float x);
int playViewerGap(float x);

// Tabs: one for each hand, one to add another if there is room, the deck to deal from, and then the buttons to
// deal and draw
enum { TAB_ADD = TABLE_MAX_HANDS, TAB_DECK, TAB_DEAL, TAB_DRAW, TAB_NONE };
int playTabAt(float x);
float playTabX(int tab, float *width); // where a tab is; the width is 0 if it is not there

float playItemSize(void);
int playItemAt(float x, float y); // or -1
void playRoll(u32 id);            // shows it
bool playIsRolling(u32 id);
int playViewed(void);             // the number of the stack that is viewed, or -1

// The selection
int playSelectedStack(void); // its number, or -1 if none is selected
int playSelectedItem(void);  // the same for dice and counters
bool playIsThere(Selection selection); // others may have taken it away
bool playSelectedCard(TablePlace *place); // the card that is selected, or the top one of a stack
bool playSelectedMany(void); // whether it is a stack of several cards
void playSelectStack(int stack);
void playSelectHand(int index); // or the closest one there is
void playSelectNext(int dx, int dy);

// The buttons in the bar for what is selected. Returns how many there are; ids are those of play.c.
int playActions(int ids[ACTIONS], const char *texts[ACTIONS]);
float playActionX(int index, int count, float *width);

// Multiplayer (playonline.c)
void playOnlineStart(void); // uses the game that was hosted or joined, if there is one
void playOnlineFrame(void);
void playGliding(u32 id, float *x, float *y); // adds how far something is from where it is going
void playTellPlayers(void);                   // who has joined or left
const char *playHolder(int seat);             // the name of a player, or NULL for this one and for 0
void playDrawHolders(void);                   // names at what others are moving
void playDrawPlayers(float y);                // on the top screen

void playDrawTable(void); // everything but dialogs
void playDrawClose(void); // the top screen
