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

#define COLOR(r, g, b) C2D_Color32(r, g, b, 0xFF)
#define CLR_BAR COLOR(0x24, 0x15, 0x0D)
#define CLR_TEXT COLOR(0xFF, 0xFF, 0xFF)
#define CLR_DIM COLOR(0xD2, 0xC6, 0xBA)
#define CLR_ACCENT COLOR(0xFF, 0xC1, 0x07) // the focused button, or where something would be dropped
// The colors of CGS
#define CLR_SELECTED COLOR(0x05, 0x80, 0x66) // around the selected card, die or counter
#define CLR_PANEL COLOR(0x0C, 0x06, 0x04)
#define CLR_FIELD COLOR(0xF5, 0xF5, 0xF5)
#define CLR_FIELD_TEXT COLOR(0x22, 0x22, 0x22)
#define CLR_PLACEHOLDER COLOR(0x8A, 0x8A, 0x8A)
#define CLR_GOLD COLOR(0xF3, 0xE0, 0x91)
#define CLR_GOLD_DARK COLOR(0xA8, 0x86, 0x4A)
#define CLR_MAROON COLOR(0x66, 0x06, 0x14)
#define CLR_MAROON_DARK COLOR(0x3C, 0x03, 0x0B)
#define CLR_GRAY COLOR(0x8A, 0x8A, 0x8A)
#define CLR_GRAY_DARK COLOR(0x4A, 0x4A, 0x4A)
#define CLR_BLANK COLOR(0x5C, 0x42, 0x30)

bool uiInit(void);
void uiExit(void);
void uiBeginFrame(void);

// Uses a font that has the characters of a language. Returns false if the console has none.
bool uiSetLanguage(const char *code);

// The wooden table of CGS. Draws the part of it from top to top + height.
void drawBackground(float width, float top, float height);

// A button with a gold frame, brighter if it is focused. The text may be empty.
void drawButton(const char *text, float x, float y, float width, float height, bool focused);

// The same, but gray, for what cannot be used.
void drawDisabledButton(const char *text, float x, float y, float width, float height);

// The title of a menu at the top of the bottom screen, with a button to close it at the right.
#define TITLE_H 26
void drawTitleBar(const char *title);

// The same, but the button to close it is at the left, and the one at the right has a trash can, for R.
#define TITLE_BUTTON_W 46 // where they can be touched
void drawTitleBarDelete(const char *title, bool canDelete);

// With an arrow to the left.
void drawBackButton(float x, float y, float width, float height);

float textWidth(const char *text, float size);

// Wraps lines if wrap > 0. Returns the y position below the text.
float drawText(const char *text, float x, float y, float size, u32 color, float wrap);

// "Name: value" with wrapped lines and the name in bold gold. Returns the y position below the text.
float drawProperty(const char *name, const char *value, float x, float y, float size, float wrap);

void drawTextCentered(const char *text, float centerX, float centerY, float size, u32 color);

// On one line, cut off with dots if it is too long.
void drawTextFit(const char *text, float x, float centerY, float size, u32 color, float maxWidth);

void drawTextRight(const char *text, float right, float centerY, float size, u32 color);

// Draw an image over the given area. Return false if it is not loaded yet.
bool drawImage(u32 image, ImageKind kind, float x, float y, float width, float height);
bool drawImageRotated(u32 image, ImageKind kind, float centerX, float centerY, float width, float height,
                      float degrees);

// The same, as large as fits the area from the top left corner of the screen, in the middle of it.
bool drawImageFit(u32 image, ImageKind kind, float width, float height);

// The card's name, set and properties, on the top screen from x to the right edge.
// Properties that would start below the given bottom are left out.
void drawCardDetails(const Game *game, const PackCard *card, float x, float bottom);

// A question over the rest of the bottom screen. The note below it may be NULL.
typedef enum { ANSWER_NONE, ANSWER_NO, ANSWER_YES } Answer;
void drawQuestion(const char *text, const char *note);
Answer questionUpdate(const Input *input); // by B, A or touch

// Vertical scrolling by touch, with momentum.
typedef struct {
    float position, velocity;
    int startX, startY, lastY;
    bool touching, dragging;
} Scroll;

// Returns true when the touch ends as a tap.
bool scrollTouch(Scroll *scroll, const Input *input, float maximum);
void scrollShow(Scroll *scroll, float top, float height, float viewHeight);
