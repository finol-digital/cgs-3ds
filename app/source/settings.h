// SPDX-License-Identifier: MIT
//
// What the player has chosen, kept on the SD card.

#pragma once

#include <stdbool.h>

typedef struct {
    char language[16]; // such as pt-BR; empty for that of the console
    bool hideReprints;
} Settings;

extern Settings g_settings;

// Reads the file, or uses the defaults. The user interface must be initialized.
void settingsLoad(const char *path);
void settingsSave(void); // does nothing if nothing has changed

// Returns false if the console has no font for it. English is then used instead.
bool settingsSetLanguage(const char *language);
bool settingsHasFont(void);

// The language to show games in.
const char *settingsLanguage(void);
