// SPDX-License-Identifier: MIT
//
// Adds games over the Internet: lists those on CGS Games, and downloads one of them or any other by the URL of its
// cgs.json. Shown instead of Games Management.

#pragma once

#include "input.h"

// Connects to Wi-Fi, then lists the games, or downloads the one at the URL. The name is for the meantime.
void storeBrowse(void);
void storeDownload(const char *url, const char *name);

// With STORE_INSTALL a pack was downloaded to DOWNLOAD_FILE in MENU_DIR. Move it to where it belongs, and call
// storeInstalled() with NULL and the name of the game, or with why that failed. The menu stays open.
typedef enum { STORE_OPEN, STORE_CLOSED, STORE_INSTALL } StoreResult;
StoreResult storeUpdate(const Input *input);
void storeInstalled(const char *error, const char *name);

void storeClose(void); // stops a download, which may take a moment

void storeDrawTop(void);
void storeDrawBottom(void);
