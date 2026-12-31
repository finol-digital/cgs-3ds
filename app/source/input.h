// SPDX-License-Identifier: MIT

#pragma once

#include <3ds.h>

typedef struct {
    u32 down, held, repeat; // KEY_* bits
    touchPosition touch;    // valid while held & KEY_TOUCH
    circlePosition circle;
} Input;

void inputRead(Input *input);

// Asks for text with the console's keyboard, or for a whole number. Starts with what text holds, and
// returns whether it was changed. Self-tests type the text of the current step.
bool inputText(const char *hint, char *text, size_t size, bool number);

// The same for text of several lines.
bool inputLines(const char *hint, char *text, size_t size);
#define INPUT_LINES_MAX 16000 // characters the keyboard takes for it

// While enabled, tells once when the console was shaken.
void inputEnableShaking(bool enable);
bool inputShaken(void);

// Call after each frame. Does something only in self-test builds (make SELFTEST=1), where input
// comes from a script and screenshots are saved to the SD card. Returns false when it is over.
bool selfTestFrame(void);
