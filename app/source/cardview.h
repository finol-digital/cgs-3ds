// SPDX-License-Identifier: MIT
//
// A close-up of a card with all its properties, on the top screen.

#pragma once

#include "game.h"
#include "input.h"

typedef struct {
    const Game *game;
    u32 card; // in the pack
    int side; // 0 is the front, n the nth card of the group's back
    float textY, textHidden; // how far the details are scrolled, and can be
} CardView;

// Starts with the front if it is another card than before.
void cardViewShow(CardView *view, const Game *game, u32 card);
void cardViewFlip(CardView *view);
void cardViewUpdate(CardView *view, const Input *input); // the Circle Pad scrolls its text

// The hints are lines on what buttons do. They stay below the text.
void cardViewDraw(CardView *view, const char *hints);

// The same for a card in play, which only shows the front if it is known. Leaves out what the card does not have.
// The note is a line above the hints, or NULL.
void cardViewDrawPlayed(CardView *view, bool known, u32 image, const char *note, const char *hints);
