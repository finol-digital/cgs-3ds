// SPDX-License-Identifier: MIT

#pragma once

#include <3ds.h>

typedef struct {
    u32 down, held, repeat; // KEY_* bits
    touchPosition touch;    // valid while held & KEY_TOUCH
    circlePosition circle;
} Input;

void inputRead(Input *input);

// Call after each frame. Does something only in self-test builds (make SELFTEST=1), where input
// comes from a script and screenshots are saved to the SD card. Returns false when it is over.
bool selfTestFrame(void);
