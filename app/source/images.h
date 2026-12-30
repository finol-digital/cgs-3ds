// SPDX-License-Identifier: MIT
//
// Card textures, loaded from the pack by a worker thread into a fixed pool of memory. The least
// recently shown images make room for new ones.

#pragma once

#include "pack.h"

#include <3ds.h>
#include <citro2d.h>

typedef enum { IMAGE_THUMB, IMAGE_ZOOM } ImageKind;

bool imagesInit(void);
void imagesExit(void);

// Sets the pack to load from; NULL before closing it. Forgets all images.
void imagesSetPack(Pack *pack);

// Call once per frame, before imageGet().
void imagesBeginFrame(void);

// Returns whether the image can be drawn in this frame. If not, it is loaded in the background for
// as long as it is asked for each frame.
bool imageGet(uint32_t image, ImageKind kind, C2D_Image *out);

bool imagesBusy(void);
u32 imagesLastLoadMs(void);
