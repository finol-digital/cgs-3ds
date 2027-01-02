// SPDX-License-Identifier: MIT
//
// Downloads games from CGS Games (https://cgs.games), which converts any cgs.json on the web to a pack. The
// pack comes without images. Those follow a few at a time, so a download can be continued later.
// Uses only standard C, POSIX, libcurl and jansson, so it can also be tested on a PC.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DOWNLOAD_URL 680 // what the console's keyboard takes
#define DOWNLOAD_TEXT 128

// Where the server is, and how to know that it is the real one.
typedef struct {
    const char *site;  // such as https://cgs.games
    const char *roots; // certificates in PEM format, or NULL for those of the system
    size_t rootsLength;
} DownloadServer;

// What the thread that downloads shares with the one that shows it.
typedef struct {
    volatile bool cancelled;       // set this to stop
    volatile uint32_t done, total; // images. The total is 0 until the pack is there
    volatile uint32_t bytes;       // of the file so far
    volatile bool waiting;         // to try again
    // When it has returned:
    uint32_t missing; // images that could not be had
    char message[160]; // why it failed
} Download;

typedef struct {
    char name[DOWNLOAD_TEXT], creator[DOWNLOAD_TEXT], copyright[DOWNLOAD_TEXT];
    char url[DOWNLOAD_URL];    // of its cgs.json
    char banner[DOWNLOAD_URL]; // of that image, or ""
} DownloadListing;

// Both take a while, so call them in a thread of their own. They return false if it failed or was cancelled.

// Makes a pack of the game at the URL of a cgs.json, or of its page on CGS Games, in DOWNLOAD_FILE of a folder.
// Continues the last download of the folder if it was the same version of the same game.
#define DOWNLOAD_FILE "download.part"
bool downloadGame(Download *download, const DownloadServer *server, const char *url, const char *folder);

// Lists the games on CGS Games by name. Free the list afterwards.
bool downloadListings(Download *download, const DownloadServer *server, DownloadListing **listings, int *count);

// Downloads banners over one connection. Call these in a thread of their own too. The first returns NULL if there
// is not enough memory. What they share with other threads, and the server, stay in use until it is closed.
typedef struct DownloadClient DownloadClient;
DownloadClient *downloadOpen(Download *download, const DownloadServer *server);
void downloadClose(DownloadClient *client);

// Gets the image at a URL as a .t3x file, as large as the zoomed images of a pack. Free it afterwards.
bool downloadBanner(DownloadClient *client, const char *url, void **data, size_t *length);
