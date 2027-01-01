// SPDX-License-Identifier: MIT

// ZL and ZR of a New 3DS for apps that may not use the service ir:rst, from which libctru reads them. The permissions of
// `make cia` lack it. They do have ir:USER, the service for the Circle Pad Pro, which a New 3DS imitates.

#pragma once

#include <3ds.h>

void triggersInit(void); // does nothing if libctru can read them
void triggersExit(void);

u32 triggersHeld(void); // KEY_ZL and KEY_ZR. Call once per frame
