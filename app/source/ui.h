// SPDX-License-Identifier: MIT
//
// Drawing shared by the screens of the app.

#pragma once

#include "game.h"
#include "images.h"
#include "input.h"

#define TOP_W 400
#define BOTTOM_W 320
#define SCREEN_H 240
#define BAR_H 20
#define THUMB_W 64
#define THUMB_H 128

#define COLOR(r, g, b) C2D_Color32(r, g, b, 0xFF)
#define CLR_TABLE COLOR(0x1B, 0x5E, 0x20)
#define CLR_BAR COLOR(0x10, 0x38, 0x13)
#define CLR_TEXT COLOR(0xFF, 0xFF, 0xFF)
#define CLR_DIM COLOR(0xB7, 0xD8, 0xB9)
#define CLR_SELECTED COLOR(0xFF, 0xC1, 0x07)
#define CLR_BLANK COLOR(0x2E, 0x7D, 0x32)

bool uiInit(void);
void uiExit(void);
void uiBeginFrame(void);

// Wraps lines if wrap > 0. Returns the y position below the text.
float drawText(const char *text, float x, float y, float size, u32 color, float wrap);

void drawTextCentered(const char *text, float centerX, float centerY, float size, u32 color);

// Draw an image over the given area. Return false if it is not loaded yet.
bool drawImage(u32 image, ImageKind kind, float x, float y, float width, float height);
bool drawImageRotated(u32 image, ImageKind kind, float centerX, float centerY, float width, float height,
                      float degrees);

// The card's name, set and properties, on the top screen from x to the right edge.
// Properties that would start below the given bottom are left out.
void drawCardDetails(const Game *game, const PackCard *card, float x, float bottom);

// Vertical scrolling by touch, with momentum.
typedef struct {
    float position, velocity;
    int startX, startY, lastY;
    bool touching, dragging;
} Scroll;

// Returns true when the touch ends as a tap.
bool scrollTouch(Scroll *scroll, const Input *input, float maximum);
void scrollShow(Scroll *scroll, float top, float height, float viewHeight);
