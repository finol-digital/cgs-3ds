// SPDX-License-Identifier: MIT

#include "banners.h"

#include "images.h"

#include <stdlib.h>
#include <string.h>

#define WORKER_STACK (128 * 1024) // for TLS
#define KEPT 12                   // banners in memory, each up to about half a megabyte

typedef struct {
    BannerState state;
    u32 image; // another number each time it is downloaded
    void *data;
    size_t length;
} Banner;

static struct {
    Thread thread;
    DownloadServer server;
    Download download;
    const DownloadListing *listings;
    int count;
    // The lock guards these:
    LightLock lock;
    CondVar wake; // another focus, or quit
    bool quit;
    int focus;
    u32 images;
    Banner *banners; // one for each listing
} s;

// The list goes round.
static int distance(int a, int b)
{
    int apart = abs(a - b);
    return apart < s.count - apart ? apart : s.count - apart;
}

// The focused one, then those that are likely next. Returns -1 if all are there.
static int nextBanner(void)
{
    static const int offsets[] = {0, 1, -1, 2};
    for (size_t i = 0; s.focus >= 0 && i < sizeof offsets / sizeof *offsets; i++) {
        int game = ((s.focus + offsets[i]) % s.count + s.count) % s.count;
        if (s.banners[game].state == BANNER_LOADING)
            return game;
    }
    return -1;
}

// Makes room for one more.
static void forgetFarthest(int focus)
{
    int kept = 0, farthest = -1;
    for (int i = 0; i < s.count; i++) {
        if (s.banners[i].state != BANNER_READY)
            continue;
        kept++;
        if (farthest < 0 || distance(i, focus) > distance(farthest, focus))
            farthest = i;
    }
    if (kept < KEPT)
        return;
    free(s.banners[farthest].data);
    s.banners[farthest] = (Banner){0};
}

static void work(void *unused)
{
    (void)unused;
    DownloadClient *client = downloadOpen(&s.download, &s.server);
    LightLock_Lock(&s.lock);
    while (!s.quit) {
        int game = nextBanner();
        if (game < 0) {
            CondVar_Wait(&s.wake, &s.lock);
            continue;
        }
        LightLock_Unlock(&s.lock);
        void *data = NULL;
        size_t length = 0;
        const char *url = s.listings[game].banner;
        bool good = client && *url && downloadBanner(client, url, &data, &length);
        LightLock_Lock(&s.lock);
        if (good) {
            forgetFarthest(s.focus >= 0 ? s.focus : game);
            s.banners[game] = (Banner){BANNER_READY, s.images++, data, length};
        } else {
            s.banners[game].state = BANNER_MISSING;
        }
    }
    LightLock_Unlock(&s.lock);
    downloadClose(client);
}

void bannersOpen(const DownloadServer *server, const DownloadListing *listings, int count)
{
    bannersClose();
    s.banners = calloc(count + 1, sizeof *s.banners);
    if (!s.banners)
        return;
    s.server = *server;
    s.listings = listings;
    s.count = count;
    s.focus = -1;
    s.quit = false;
    memset(&s.download, 0, sizeof s.download);
    LightLock_Init(&s.lock);
    CondVar_Init(&s.wake);
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    s.thread = threadCreate(work, NULL, WORKER_STACK, priority + 2, -2, false); // as in store.c
    if (!s.thread) {
        free(s.banners);
        s.banners = NULL;
    }
}

void bannersClose(void)
{
    if (!s.banners)
        return;
    s.download.cancelled = true;
    LightLock_Lock(&s.lock);
    s.quit = true;
    CondVar_Broadcast(&s.wake);
    LightLock_Unlock(&s.lock);
    threadJoin(s.thread, U64_MAX);
    threadFree(s.thread);
    s.thread = NULL;
    imagesSetSource(NULL, NULL); // which may read from them
    for (int i = 0; i < s.count; i++)
        free(s.banners[i].data);
    free(s.banners);
    s.banners = NULL;
}

// Called on the thread that loads images.
static size_t readBanner(void *unused, uint32_t image, bool zoom, void *buffer, size_t capacity)
{
    (void)unused;
    size_t length = 0;
    LightLock_Lock(&s.lock);
    for (int i = 0; i < s.count && zoom; i++) {
        const Banner *banner = &s.banners[i];
        if (banner->state == BANNER_READY && banner->image == image && banner->length <= capacity) {
            memcpy(buffer, banner->data, banner->length);
            length = banner->length;
        }
    }
    LightLock_Unlock(&s.lock);
    return length;
}

void bannersUseImages(void)
{
    if (s.banners)
        imagesSetSource(readBanner, NULL);
}

void bannersFocus(int game)
{
    if (!s.banners)
        return;
    LightLock_Lock(&s.lock);
    if (s.focus != game) {
        s.focus = game;
        CondVar_Signal(&s.wake);
    }
    LightLock_Unlock(&s.lock);
}

BannerState bannersGet(int game, u32 *image)
{
    if (!s.banners)
        return BANNER_MISSING;
    LightLock_Lock(&s.lock);
    BannerState state = s.banners[game].state;
    *image = s.banners[game].image;
    LightLock_Unlock(&s.lock);
    return state;
}
