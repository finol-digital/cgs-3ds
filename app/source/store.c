// SPDX-License-Identifier: MIT

#include "store.h"

#include "banners.h"
#include "download.h"
#include "menu.h"
#include "online.h"
#include "text.h"
#include "ui.h"

#include <curl/curl.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef CGS_GAMES
#define CGS_GAMES "https://cgs.games" // the Makefile can set another one for tests
#endif

#define WORKER_STACK (128 * 1024) // for TLS
#define BUTTONS_Y 210
#define BANNER_H 148
#define VIEW_H (BUTTONS_Y - TITLE_H)
#define MARGIN 8
#define ROW_H 32
#define BUTTON_H 27
#define ROWS (VIEW_H / ROW_H) // to skip at once

extern const u8 roots_pem[]; // app/data/roots.pem, see the Makefile
extern const u32 roots_pem_size;

typedef enum {
    CONNECTING,  // to Wi-Fi
    LISTING,     // the worker gets the list of games
    CHOOSING,    // one of them
    DOWNLOADING, // the worker gets a game
    INSTALLING,  // the app is told
    DONE,
    FAILED,
} State;

static struct {
    State state;
    bool browsing; // whether to go back to the list
    bool stopping; // once the worker has noticed
    Thread thread;
    volatile bool finished; // the worker is, and with this result:
    volatile bool good;
    bool curl;
    Download download;
    char url[DOWNLOAD_URL], name[GAME_TEXT]; // of the game to download
    u64 started;
    u32 startedAt; // images that were there from an earlier download
    DownloadListing *listings;
    int count, focus;
    Scroll scroll;
} s;

// --- Worker ---

static DownloadServer server(void)
{
    return (DownloadServer){CGS_GAMES, (const char *)roots_pem, roots_pem_size};
}

static void work(void *unused)
{
    (void)unused;
    const DownloadServer site = server();
    if (s.state == LISTING)
        s.good = downloadListings(&s.download, &site, &s.listings, &s.count);
    else
        s.good = downloadGame(&s.download, &site, s.url, MENU_DIR);
    __sync_synchronize();
    s.finished = true;
}

static void fail(const char *message)
{
    snprintf(s.download.message, sizeof s.download.message, "%s", message);
    s.state = FAILED;
}

static void startWorker(State state)
{
    s.state = state;
    s.finished = s.stopping = false;
    s.startedAt = UINT32_MAX;
    memset(&s.download, 0, sizeof s.download);
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    // Encryption takes long, so it must not delay the screen or the images.
    s.thread = threadCreate(work, NULL, WORKER_STACK, priority + 2, -2, false);
    if (!s.thread)
        fail("Not enough memory");
}

static void joinWorker(void)
{
    if (!s.thread)
        return;
    threadJoin(s.thread, U64_MAX);
    threadFree(s.thread);
    s.thread = NULL;
}

// --- States ---

static void freeList(void)
{
    free(s.listings);
    s.listings = NULL;
    s.count = s.focus = 0;
    s.scroll = (Scroll){0};
}

static void choose(void)
{
    s.state = CHOOSING;
    bannersUseImages(); // adding a game loads those of the menu
}

static void openNetwork(void)
{
    bannersFocus(-1); // the game comes first
    s.state = CONNECTING;
    networkOpen();
}

void storeBrowse(void)
{
    storeClose();
    s.browsing = true;
    openNetwork();
}

void storeDownload(const char *url, const char *name)
{
    textCopy(s.url, sizeof s.url, url, strlen(url));
    textCopy(s.name, sizeof s.name, name, strlen(name));
    if (!s.browsing)
        storeClose();
    openNetwork();
}

void storeClose(void)
{
    s.download.cancelled = true;
    joinWorker();
    bannersClose();
    if (s.listings)
        menuLoadImages(); // instead of the banners
    freeList();
    if (s.curl)
        curl_global_cleanup();
    s.curl = s.browsing = false;
    networkClose();
}

static void updateConnecting(void)
{
    NetworkState network = networkUpdate();
    if (network == NETWORK_FAILED) {
        networkClose(); // so that it can be tried again
        fail("There is no Wi-Fi. Check the Internet settings of the console.");
    } else if (network == NETWORK_READY) {
        if (!s.curl && curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            fail("Not enough memory");
            return;
        }
        s.curl = true;
        startWorker(s.browsing && !s.listings ? LISTING : DOWNLOADING);
    }
}

// The buttons below, if there is only one, and in the corner.
static bool closeTouched(const Input *input)
{
    return (input->down & KEY_TOUCH) &&
           (input->touch.py >= BUTTONS_Y || (input->touch.py < TITLE_H && input->touch.px >= BOTTOM_W - 40));
}

// Returns STORE_INSTALL once a game is there.
static StoreResult updateWorking(const Input *input)
{
    if ((input->down & KEY_B) || closeTouched(input))
        s.download.cancelled = s.stopping = true;
    if (s.startedAt == UINT32_MAX && s.download.total > 0) {
        s.started = osGetTime();
        s.startedAt = s.download.done;
    }
    if (!s.finished)
        return STORE_OPEN;
    joinWorker();
    if (s.good) {
        if (s.state == LISTING) {
            const DownloadServer site = server();
            bannersOpen(&site, s.listings, s.count);
            choose();
            return STORE_OPEN;
        }
        s.state = INSTALLING;
        return STORE_INSTALL;
    }
    if (!s.stopping) {
        s.state = FAILED;
        return STORE_OPEN;
    }
    if (!s.listings)
        return STORE_CLOSED;
    choose();
    return STORE_OPEN;
}

void storeInstalled(const char *error, const char *name)
{
    if (error) {
        fail(error);
        return;
    }
    textCopy(s.name, sizeof s.name, name, strlen(name));
    s.state = DONE;
}

static void chooseFocused(void)
{
    const DownloadListing *listing = &s.listings[s.focus];
    storeDownload(listing->url, listing->name);
}

static float hiddenHeight(void)
{
    return fmaxf(0, s.count * ROW_H + MARGIN - VIEW_H);
}

static StoreResult updateList(const Input *input)
{
    if (input->down & (KEY_B | KEY_START))
        return STORE_CLOSED;
    if (s.count == 0)
        return STORE_OPEN;
    if (input->down & KEY_A) {
        chooseFocused();
        return STORE_OPEN;
    }
    int before = s.focus;
    if (input->repeat & KEY_DOWN)
        s.focus = (s.focus + 1) % s.count;
    else if (input->repeat & KEY_UP)
        s.focus = (s.focus + s.count - 1) % s.count;
    else if (input->repeat & (KEY_R | KEY_RIGHT))
        s.focus = s.focus + ROWS < s.count ? s.focus + ROWS : s.count - 1;
    else if (input->repeat & (KEY_L | KEY_LEFT))
        s.focus = s.focus > ROWS ? s.focus - ROWS : 0;
    if (s.focus != before)
        scrollShow(&s.scroll, s.focus * ROW_H, ROW_H + MARGIN, VIEW_H);
    if (!scrollTouch(&s.scroll, input, hiddenHeight()))
        return STORE_OPEN;
    int x = s.scroll.startX, y = s.scroll.startY;
    if (y < TITLE_H)
        return x >= BOTTOM_W - 40 ? STORE_CLOSED : STORE_OPEN;
    if (y >= BUTTONS_Y) {
        if (x < BOTTOM_W / 2)
            return STORE_CLOSED;
        chooseFocused();
        return STORE_OPEN;
    }
    int row = floorf((y - TITLE_H - MARGIN / 2 + s.scroll.position) / ROW_H);
    if (row >= 0 && row < s.count) {
        if (row == s.focus)
            chooseFocused();
        else
            s.focus = row;
    }
    return STORE_OPEN;
}

static StoreResult updateChoosing(const Input *input)
{
    StoreResult result = updateList(input);
    if (s.state == CHOOSING && s.count > 0)
        bannersFocus(s.focus);
    return result;
}

StoreResult storeUpdate(const Input *input)
{
    switch (s.state) {
    case CONNECTING:
        if ((input->down & KEY_B) || closeTouched(input))
            return STORE_CLOSED;
        updateConnecting();
        break;
    case LISTING:
    case DOWNLOADING: return updateWorking(input);
    case CHOOSING: return updateChoosing(input);
    case INSTALLING: break;
    case DONE:
    case FAILED:
        if (!(input->down & (KEY_A | KEY_B | KEY_START)) && !closeTouched(input))
            break;
        if (!s.listings)
            return STORE_CLOSED;
        choose();
        break;
    }
    return STORE_OPEN;
}

// --- Drawing ---

static void drawListing(const DownloadListing *listing)
{
    u32 image;
    BannerState banner = bannersGet(s.focus, &image);
    if (banner == BANNER_MISSING)
        drawTextCentered("No banner", TOP_W / 2, BANNER_H / 2, 0.5f, CLR_DIM);
    else if (banner == BANNER_LOADING || !drawImageFit(image, IMAGE_ZOOM, TOP_W, BANNER_H))
        drawTextCentered("Loading the banner...", TOP_W / 2, BANNER_H / 2, 0.5f, CLR_DIM);
    drawTextFit(listing->name, 12, 162, 0.65f, CLR_GOLD, TOP_W - 24);
    char text[DOWNLOAD_TEXT + 16];
    snprintf(text, sizeof text, "by %s", listing->creator);
    drawTextFit(text, 12, 182, 0.5f, CLR_TEXT, TOP_W - 24);
    drawTextFit(listing->copyright, 12, 200, 0.45f, CLR_DIM, TOP_W - 24);
}

static void formatTime(char *out, size_t size, u32 seconds)
{
    if (seconds >= 3600)
        snprintf(out, size, "about %lu h %lu min left", seconds / 3600, seconds % 3600 / 60);
    else if (seconds >= 60)
        snprintf(out, size, "about %lu min left", (seconds + 30) / 60);
    else
        snprintf(out, size, "less than a minute left");
}

static void drawProgress(void)
{
    u32 done = s.download.done, total = s.download.total, bytes = s.download.bytes;
    drawText(s.name, 20, 24, 0.8f, CLR_GOLD, TOP_W - 40);
    if (s.stopping) {
        drawText("Stopping...", 20, 110, 0.55f, CLR_TEXT, 0);
        return;
    }
    if (total == 0) {
        drawText(bytes > 0 ? "Downloading the cards..." : "CGS Games prepares the game for this console. This can take "
                                                          "a few minutes if it has many cards.",
                 20, 110, 0.55f, CLR_TEXT, TOP_W - 40);
    } else {
        char text[96], left[48] = "";
        snprintf(text, sizeof text, "%lu of %lu images, %.1f MB", done, total, bytes / 1048576.0);
        drawText(text, 20, 110, 0.55f, CLR_TEXT, 0);
        C2D_DrawRectSolid(20, 132, 0.5f, TOP_W - 40, 12, CLR_GOLD_DARK);
        C2D_DrawRectSolid(21, 133, 0.5f, TOP_W - 42, 10, CLR_PANEL);
        C2D_DrawRectSolid(21, 133, 0.5f, (TOP_W - 42) * (float)done / total, 10, CLR_GOLD);
        u32 loaded = s.startedAt == UINT32_MAX ? 0 : done - s.startedAt, elapsed = (osGetTime() - s.started) / 1000;
        if (loaded >= 16 && elapsed >= 5)
            formatTime(left, sizeof left, (u64)elapsed * (total - done) / loaded);
        drawText(left, 20, 150, 0.5f, CLR_DIM, 0);
    }
    if (s.download.waiting)
        drawText("The connection was lost. Trying again...", 20, 176, 0.5f, CLR_GOLD_DARK, TOP_W - 40);
}

void storeDrawTop(void)
{
    drawBackground(TOP_W, 0, SCREEN_H);
    const char *hint = "";
    switch (s.state) {
    case CONNECTING: drawText("Connecting to Wi-Fi...", 20, 110, 0.55f, CLR_TEXT, 0); break;
    case LISTING: drawText("Getting the list of games...", 20, 110, 0.55f, CLR_TEXT, 0); break;
    case CHOOSING:
        if (s.count > 0)
            drawListing(&s.listings[s.focus]);
        hint = s.count > 0 && menuFindUrl(s.listings[s.focus].url) >= 0
                   ? "You have this game. Download it again to update it."
                   : "Games by the community, from cgs.games";
        break;
    case DOWNLOADING:
        drawProgress();
        hint = "If you stop, the next download of this game continues from there.";
        break;
    case INSTALLING:
    case DONE: {
        drawText(s.name, 20, 24, 0.8f, CLR_GOLD, TOP_W - 40);
        drawText("The game was added.", 20, 110, 0.55f, CLR_TEXT, TOP_W - 40);
        if (s.download.missing > 0) {
            char text[96];
            snprintf(text, sizeof text, "%lu of its images could not be downloaded.", s.download.missing);
            drawText(text, 20, 136, 0.5f, CLR_DIM, TOP_W - 40);
        }
        break;
    }
    case FAILED:
        drawText("This did not work", 20, 24, 0.8f, CLR_GOLD, TOP_W - 40);
        drawText(s.download.message, 20, 84, 0.55f, CLR_TEXT, TOP_W - 40);
        break;
    }
    C2D_DrawRectSolid(0, 214, 0.5f, TOP_W, SCREEN_H - 214, CLR_PANEL);
    drawTextCentered(hint, TOP_W / 2, 227, 0.45f, CLR_GOLD_DARK);
}

static void drawList(void)
{
    if (s.count == 0)
        drawTextCentered("No games found", BOTTOM_W / 2, 110, 0.55f, CLR_TEXT);
    for (int i = 0; i < s.count; i++) {
        float y = floorf(TITLE_H + MARGIN + i * ROW_H - s.scroll.position);
        if (y >= BUTTONS_Y || y + BUTTON_H <= TITLE_H)
            continue;
        bool installed = menuFindUrl(s.listings[i].url) >= 0;
        drawButton("", MARGIN, y, BOTTOM_W - 2 * MARGIN, BUTTON_H, i == s.focus);
        drawTextFit(s.listings[i].name, MARGIN + 10, y + BUTTON_H / 2, 0.52f, CLR_TEXT,
                    BOTTOM_W - 2 * MARGIN - (installed ? 84 : 20));
        if (installed)
            drawTextRight("installed", BOTTOM_W - MARGIN - 8, y + BUTTON_H / 2, 0.4f, CLR_GOLD_DARK);
    }
    float hidden = hiddenHeight();
    if (hidden > 0) {
        float bar = VIEW_H * VIEW_H / (hidden + VIEW_H);
        C2D_DrawRectSolid(BOTTOM_W - 3, TITLE_H + (VIEW_H - bar) * s.scroll.position / hidden, 0.5f, 3, bar, CLR_MAROON);
    }
}

void storeDrawBottom(void)
{
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    if (s.state == CHOOSING)
        drawList();
    drawTitleBar(s.state == LISTING || s.state == CHOOSING ? "CGS Games" : "Add Game");
    C2D_DrawRectSolid(0, BUTTONS_Y, 0.5f, BOTTOM_W, SCREEN_H - BUTTONS_Y, CLR_PANEL);
    float height = SCREEN_H - BUTTONS_Y - 4;
    if (s.state == CHOOSING) {
        drawButton("B: Close", 1, BUTTONS_Y + 2, BOTTOM_W / 2 - 2, height, false);
        if (s.count > 0)
            drawButton("A: Download", BOTTOM_W / 2 + 1, BUTTONS_Y + 2, BOTTOM_W / 2 - 2, height, false);
    } else if (s.state == DONE || s.state == FAILED) {
        drawButton("A: OK", 1, BUTTONS_Y + 2, BOTTOM_W - 2, height, false);
    } else {
        drawButton("B: Cancel", 1, BUTTONS_Y + 2, BOTTOM_W - 2, height, false);
    }
}
