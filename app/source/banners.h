// SPDX-License-Identifier: MIT
//
// The banners of the games on CGS Games. A worker thread downloads that of the focused game, then those
// of the games next to it. Only some are kept in memory.

#pragma once

#include "download.h"

#include <3ds.h>

typedef enum { BANNER_LOADING, BANNER_READY, BANNER_MISSING } BannerState;

// The listings and the server stay in use until bannersClose(). Without enough memory, all are missing.
void bannersOpen(const DownloadServer *server, const DownloadListing *listings, int count);
void bannersClose(void); // waits for the worker. Images then need another source

// Makes the banners the source of images. Call it again after another one was set.
void bannersUseImages(void);

// The game to download the banner of, or -1 for none.
void bannersFocus(int game);

// The image is set if it is ready. It has only the kind IMAGE_ZOOM.
BannerState bannersGet(int game, u32 *image);
