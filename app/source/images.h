// SPDX-License-Identifier: MIT
//
// Card textures, loaded from a pack by a worker thread into a fixed pool of memory. The least
// recently shown images make room for new ones.

#pragma once

#include "pack.h"

#include <3ds.h>
#include <citro2d.h>

typedef enum { IMAGE_THUMB, IMAGE_ZOOM } ImageKind;

bool imagesInit(void);
void imagesExit(void);

// Reads an image's .t3x file. Called on the worker thread. Returns its length, or 0 on error.
typedef size_t (*ImageReader)(void *source, uint32_t image, bool zoom, void *buffer, size_t capacity);

// Sets where to load from, and forgets all images. Afterwards the previous source is no longer
// used. The reader is NULL for none.
void imagesSetSource(ImageReader reader, void *source);
void imagesSetPack(Pack *pack);

// Call once per frame, before imageGet().
void imagesBeginFrame(void);

// Returns whether the image can be drawn in this frame. If not, it is loaded in the background for
// as long as it is asked for each frame.
bool imageGet(uint32_t image, ImageKind kind, C2D_Image *out);

bool imagesBusy(void);
u32 imagesLastLoadMs(void);
