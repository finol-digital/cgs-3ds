// SPDX-License-Identifier: MIT

#include "images.h"

#include <stdlib.h>
#include <string.h>

// The format's limits: 64x128 thumbnails and 256x512 zooms, at most 4 bytes per pixel.
#define THUMB_BYTES (64 * 128 * 4)
#define ZOOM_BYTES (256 * 512 * 4)
#define THUMB_SLOTS 96 // 3 MB; about six screens of cards
#define ZOOM_SLOTS 4   // 2 MB
#define SLOTS (THUMB_SLOTS + ZOOM_SLOTS)
#define T3X_HEADER 17
#define FILE_BYTES (T3X_HEADER + 4 + ZOOM_BYTES / 8 * 9) // LZ11's worst case
#define WORKER_STACK 0x10000

typedef enum { EMPTY, WANTED, LOADING, LOADED, READY, FAILED } SlotState;

typedef struct {
    SlotState state;
    u32 image;
    u32 lastUsed; // frame number
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
} Slot;

static Slot s_slots[SLOTS]; // thumbnails, then zooms
static u32 s_frame;
static ImageReader s_reader;
static void *s_source;
static u8 *s_file;
static u32 s_lastLoadMs;
static bool s_quit;
static Thread s_thread;
static LightLock s_lock; // guards all of the above except the data of LOADING slots
static CondVar s_wake;   // new work, or quit
static CondVar s_done;   // a load has finished

static bool isZoom(const Slot *slot)
{
    return slot - s_slots >= THUMB_SLOTS;
}

static u16 read16(const u8 *p)
{
    return p[0] | p[1] << 8;
}

// Runs without the lock. Decompresses straight into the slot's texture memory.
static bool loadSlot(Slot *slot, ImageReader reader, void *source)
{
    bool zoom = isZoom(slot);
    size_t length = reader(source, slot->image, zoom, s_file, FILE_BYTES);
    if (length < T3X_HEADER + 4 || read16(s_file) != 1)
        return false;

    u32 width = 8 << (s_file[2] & 7), height = 8 << (s_file[2] >> 3 & 7);
    GPU_TEXCOLOR format = s_file[3];
    if (format != GPU_RGBA8 && format != GPU_RGB565)
        return false;
    size_t size = width * height * (format == GPU_RGBA8 ? 4 : 2);
    if (size > (zoom ? ZOOM_BYTES : THUMB_BYTES))
        return false;

    slot->tex.fmt = format;
    slot->tex.size = size;
    slot->tex.width = width;
    slot->tex.height = height;
    slot->sub = (Tex3DS_SubTexture){
        .width = read16(s_file + 5),
        .height = read16(s_file + 7),
        .left = read16(s_file + 9) / 1024.0f,
        .top = read16(s_file + 11) / 1024.0f,
        .right = read16(s_file + 13) / 1024.0f,
        .bottom = read16(s_file + 15) / 1024.0f,
    };
    return decompress(slot->tex.data, size, NULL, s_file + T3X_HEADER, length - T3X_HEADER);
}

// The most recently wanted slot; the zoomed card before thumbnails.
static Slot *nextWanted(void)
{
    Slot *best = NULL;
    for (int i = SLOTS - 1; i >= 0; i--)
        if (s_slots[i].state == WANTED && (!best || s_slots[i].lastUsed > best->lastUsed))
            best = &s_slots[i];
    return best;
}

static void worker(void *unused)
{
    (void)unused;
    LightLock_Lock(&s_lock);
    while (!s_quit) {
        Slot *slot = nextWanted();
        if (!slot) {
            CondVar_Wait(&s_wake, &s_lock);
            continue;
        }
        slot->state = LOADING;
        ImageReader reader = s_reader;
        void *source = s_source;
        LightLock_Unlock(&s_lock);

        u64 start = osGetTime();
        bool ok = loadSlot(slot, reader, source);

        LightLock_Lock(&s_lock);
        s_lastLoadMs = osGetTime() - start;
        slot->state = ok ? LOADED : FAILED;
        CondVar_Broadcast(&s_done);
    }
    LightLock_Unlock(&s_lock);
}

bool imagesInit(void)
{
    LightLock_Init(&s_lock);
    CondVar_Init(&s_wake);
    CondVar_Init(&s_done);
    s_file = malloc(FILE_BYTES);
    if (!s_file)
        return false;
    for (int i = 0; i < SLOTS; i++) {
        Slot *slot = &s_slots[i];
        bool zoom = isZoom(slot);
        if (!C3D_TexInit(&slot->tex, zoom ? 256 : 64, zoom ? 512 : 128, GPU_RGBA8))
            return false;
        C3D_TexSetFilter(&slot->tex, GPU_LINEAR, GPU_LINEAR);
    }

    // Below the UI's priority, so loading only uses time the UI leaves over.
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    s_thread = threadCreate(worker, NULL, WORKER_STACK, priority + 1, -2, false);
    return s_thread != NULL;
}

void imagesExit(void)
{
    if (s_thread) {
        LightLock_Lock(&s_lock);
        s_quit = true;
        CondVar_Broadcast(&s_wake);
        LightLock_Unlock(&s_lock);
        threadJoin(s_thread, U64_MAX);
        threadFree(s_thread);
        s_thread = NULL;
    }
    for (int i = 0; i < SLOTS; i++)
        if (s_slots[i].tex.data)
            C3D_TexDelete(&s_slots[i].tex);
    free(s_file);
}

void imagesSetSource(ImageReader reader, void *source)
{
    LightLock_Lock(&s_lock);
    for (int i = 0; i < SLOTS; i++) {
        while (s_slots[i].state == LOADING)
            CondVar_Wait(&s_done, &s_lock);
        s_slots[i].state = EMPTY; // lastUsed stays: the GPU may still be drawing it
    }
    s_reader = reader;
    s_source = source;
    LightLock_Unlock(&s_lock);
}

static size_t readFromPack(void *pack, uint32_t image, bool zoom, void *buffer, size_t capacity)
{
    return packReadImage(pack, image, zoom, buffer, capacity);
}

void imagesSetPack(Pack *pack)
{
    imagesSetSource(readFromPack, pack);
}

void imagesBeginFrame(void)
{
    LightLock_Lock(&s_lock);
    s_frame++;
    // Drop requests for images that have scrolled away.
    for (int i = 0; i < SLOTS; i++)
        if (s_slots[i].state == WANTED && s_slots[i].lastUsed + 2 < s_frame)
            s_slots[i].state = EMPTY;
    LightLock_Unlock(&s_lock);
}

bool imageGet(uint32_t image, ImageKind kind, C2D_Image *out)
{
    if (image == PACK_NONE)
        return false;

    int first = kind == IMAGE_ZOOM ? THUMB_SLOTS : 0, end = kind == IMAGE_ZOOM ? SLOTS : THUMB_SLOTS;
    Slot *found = NULL, *oldest = NULL;
    LightLock_Lock(&s_lock);
    for (int i = first; i < end && !found; i++) {
        Slot *slot = &s_slots[i];
        if (slot->state != EMPTY && slot->image == image)
            found = slot;
        // The GPU may still use what was drawn in the last two frames.
        else if (slot->state != LOADING && slot->state != WANTED &&
                 slot->lastUsed + 2 < s_frame && (!oldest || slot->lastUsed < oldest->lastUsed))
            oldest = slot;
    }

    bool ready = false;
    if (found) {
        found->lastUsed = s_frame;
        if (found->state == LOADED) {
            C3D_TexFlush(&found->tex);
            found->state = READY;
        }
        ready = found->state == READY;
        if (ready)
            *out = (C2D_Image){.tex = &found->tex, .subtex = &found->sub};
    } else if (oldest && s_reader) {
        oldest->state = WANTED;
        oldest->image = image;
        oldest->lastUsed = s_frame;
        CondVar_Signal(&s_wake);
    }
    LightLock_Unlock(&s_lock);
    return ready;
}

bool imagesBusy(void)
{
    bool busy = false;
    LightLock_Lock(&s_lock);
    for (int i = 0; i < SLOTS; i++)
        busy |= s_slots[i].state == WANTED || s_slots[i].state == LOADING;
    LightLock_Unlock(&s_lock);
    return busy;
}

u32 imagesLastLoadMs(void)
{
    return s_lastLoadMs;
}
