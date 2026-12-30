// SPDX-License-Identifier: MIT
//
// Card viewer: pick a game pack from the SD card and browse its cards. The bottom screen shows the
// cards, the top screen the selected one.

#include "game.h"
#include "images.h"
#include "input.h"

#include <ctype.h>
#include <dirent.h>
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TOP_W 400
#define BOTTOM_W 320
#define SCREEN_H 240
#define PACK_DIR "sdmc:/cgs-3ds"
#define MAX_PACKS 64
#define MAX_PATH 256

#define BAR_H 20
#define LIST_ROW_H 40
#define COLUMNS 4
#define COLUMN_W (BOTTOM_W / COLUMNS)
#define THUMB_W 64
#define THUMB_H 128
#define GAP 8
#define TAP_DISTANCE 6

#define COLOR(r, g, b) C2D_Color32(r, g, b, 0xFF)
#define CLR_TABLE COLOR(0x1B, 0x5E, 0x20)
#define CLR_BAR COLOR(0x10, 0x38, 0x13)
#define CLR_TEXT COLOR(0xFF, 0xFF, 0xFF)
#define CLR_DIM COLOR(0xB7, 0xD8, 0xB9)
#define CLR_SELECTED COLOR(0xFF, 0xC1, 0x07)
#define CLR_BLANK COLOR(0x2E, 0x7D, 0x32)

// Vertical scrolling by touch, with momentum.
typedef struct {
    float position, velocity;
    int startX, startY, lastY;
    bool touching, dragging;
} Scroll;

typedef struct {
    bool quit, stats;
    char message[128]; // shown on the game list

    char packs[MAX_PACKS][MAX_PATH]; // file names
    int packCount, packSelected;
    Scroll packScroll;

    bool open; // whether a game is
    Game game;
    u32 *shown; // cards passing the search, one per group of cards that differ only in their back
    int shownCount, selected;
    char search[32];
    Scroll scroll;
    float thumbW, thumbH;
    int side; // 0 is the front, n the nth card of the group's back
    bool large;
    float panY; // 0 at the top, negative further down
} App;

static App s_app;
static C2D_TextBuf s_text;

// --- Text ---

static float drawText(const char *text, float x, float y, float size, u32 color, float wrap)
{
    C2D_Text parsed;
    C2D_TextParse(&parsed, s_text, text);
    C2D_TextOptimize(&parsed);
    float height;
    if (wrap > 0) {
        C2D_DrawText(&parsed, C2D_WithColor | C2D_WordWrap, x, y, 0.5f, size, size, color, wrap);
        // Lines after wrapping are not reported, so estimate them from the unwrapped width.
        float width;
        C2D_TextGetDimensions(&parsed, size, size, &width, &height);
        height *= ceilf(width * 1.1f / wrap);
    } else {
        C2D_DrawText(&parsed, C2D_WithColor, x, y, 0.5f, size, size, color);
        C2D_TextGetDimensions(&parsed, size, size, NULL, &height);
    }
    return y + height;
}

// --- Scrolling ---

// Returns true when the touch ends as a tap.
static bool scrollTouch(Scroll *scroll, const Input *input, float maximum)
{
    bool tapped = false;
    if (input->down & KEY_TOUCH) {
        scroll->touching = true;
        scroll->dragging = false;
        scroll->velocity = 0;
        scroll->startX = input->touch.px;
        scroll->startY = scroll->lastY = input->touch.py;
    } else if (scroll->touching && (input->held & KEY_TOUCH)) {
        int y = input->touch.py;
        if (abs(y - scroll->startY) > TAP_DISTANCE)
            scroll->dragging = true;
        if (scroll->dragging) {
            float moved = scroll->lastY - y;
            scroll->position += moved;
            scroll->velocity = scroll->velocity * 0.5f + moved * 0.5f;
            scroll->lastY = y;
        }
    } else if (scroll->touching) {
        scroll->touching = false;
        tapped = !scroll->dragging;
    } else {
        scroll->position += scroll->velocity;
        scroll->velocity *= 0.95f;
        if (fabsf(scroll->velocity) < 0.2f)
            scroll->velocity = 0;
    }

    if (maximum < 0)
        maximum = 0;
    if (scroll->position < 0 || scroll->position > maximum) {
        scroll->position = scroll->position < 0 ? 0 : maximum;
        scroll->velocity = 0;
    }
    return tapped;
}

static void scrollShow(Scroll *scroll, float top, float height, float viewHeight)
{
    scroll->velocity = 0;
    if (scroll->position > top)
        scroll->position = top;
    if (scroll->position < top + height - viewHeight)
        scroll->position = top + height - viewHeight;
}

// --- Game list ---

static int compareNames(const void *a, const void *b)
{
    return strcasecmp(a, b);
}

static void findPacks(App *app)
{
    app->packCount = 0;
    mkdir(PACK_DIR, 0777);
    DIR *directory = opendir(PACK_DIR);
    if (!directory) {
        snprintf(app->message, sizeof app->message, "The SD card cannot be read");
        return;
    }
    struct dirent *entry;
    while (app->packCount < MAX_PACKS && (entry = readdir(directory))) {
        size_t length = strlen(entry->d_name);
        if (length > 8 && length < MAX_PATH - sizeof PACK_DIR - 1 && entry->d_name[0] != '.' &&
            strcasecmp(entry->d_name + length - 8, ".cgspack") == 0)
            strcpy(app->packs[app->packCount++], entry->d_name);
    }
    closedir(directory);
    qsort(app->packs, app->packCount, sizeof *app->packs, compareNames);
    if (app->packSelected >= app->packCount)
        app->packSelected = 0;
}

static bool contains(const char *text, const char *part)
{
    size_t length = strlen(part);
    for (; *text; text++)
        if (strncasecmp(text, part, length) == 0)
            return true;
    return length == 0;
}

static const PackCard *s_sortCards;

static int compareOrder(const void *a, const void *b)
{
    u32 orderA = s_sortCards[*(const u32 *)a].order, orderB = s_sortCards[*(const u32 *)b].order;
    return (orderA > orderB) - (orderA < orderB);
}

static void applySearch(App *app)
{
    const Pack *pack = &app->game.pack;
    app->shownCount = 0;
    app->selected = 0;
    app->side = 0;
    app->panY = 0;
    app->scroll = (Scroll){0};
    u8 *seen = calloc(pack->rowCount ? pack->rowCount : 1, 1);
    for (u32 i = 0; i < pack->cardCount; i++) {
        const PackCard *card = &pack->cards[i];
        if (seen && seen[card->row])
            continue;
        if (seen)
            seen[card->row] = 1;
        if (contains(packString(pack, card->name), app->search))
            app->shown[app->shownCount++] = i;
    }
    free(seen);

    // The game's own order suits browsing better than the pack's: 2, 3 ... 10, not 10, 2, 3.
    s_sortCards = pack->cards;
    qsort(app->shown, app->shownCount, sizeof *app->shown, compareOrder);
}

static void openGame(App *app)
{
    char path[MAX_PATH];
    snprintf(path, sizeof path, PACK_DIR "/%.200s", app->packs[app->packSelected]);
    const char *error = gameOpen(&app->game, path);
    if (!error) {
        app->shown = malloc((app->game.pack.cardCount + 1) * sizeof *app->shown);
        if (!app->shown) {
            gameClose(&app->game);
            error = "Not enough memory";
        }
    }
    snprintf(app->message, sizeof app->message, "%s", error ? error : "");
    if (error)
        return;

    float scale = fminf(THUMB_W / app->game.cardWidth, THUMB_H / app->game.cardHeight);
    app->thumbW = roundf(app->game.cardWidth * scale);
    app->thumbH = roundf(app->game.cardHeight * scale);
    app->search[0] = '\0';
    app->large = false;
    app->open = true;
    imagesSetPack(&app->game.pack);
    applySearch(app);
}

static void closeGame(App *app)
{
    if (!app->open)
        return;
    imagesSetPack(NULL);
    gameClose(&app->game);
    free(app->shown);
    app->shown = NULL;
    app->open = false;
}

static void updateList(App *app, const Input *input)
{
    float view = SCREEN_H - BAR_H;
    int before = app->packSelected;
    if ((input->repeat & KEY_DOWN) && app->packSelected + 1 < app->packCount)
        app->packSelected++;
    if ((input->repeat & KEY_UP) && app->packSelected > 0)
        app->packSelected--;
    if (app->packSelected != before)
        scrollShow(&app->packScroll, app->packSelected * LIST_ROW_H, LIST_ROW_H, view);

    bool choose = input->down & KEY_A;
    if (scrollTouch(&app->packScroll, input, app->packCount * LIST_ROW_H - view)) {
        int row = (app->packScroll.startY - BAR_H + app->packScroll.position) / LIST_ROW_H;
        if (app->packScroll.startY >= BAR_H && row < app->packCount) {
            app->packSelected = row;
            choose = true;
        }
    }
    if (input->down & KEY_X)
        findPacks(app);
    else if (choose && app->packCount > 0)
        openGame(app);
}

static void drawListTop(const App *app)
{
    drawText("Card Game Simulator", 20, 20, 0.9f, CLR_TEXT, 0);
    if (app->packCount == 0)
        drawText("No games found. Send a game pack with CGS Receiver, or copy it to the cgs-3ds "
                 "folder on the SD card. Then press X.",
                 20, 70, 0.6f, CLR_TEXT, TOP_W - 40);
    else
        drawText("Choose a game", 20, 70, 0.6f, CLR_TEXT, 0);
    drawText(app->message, 20, 140, 0.6f, CLR_SELECTED, TOP_W - 40);
    drawText("A: open   X: refresh   START: exit", 20, 212, 0.5f, CLR_DIM, 0);
}

static void drawListBottom(const App *app)
{
    for (int i = 0; i < app->packCount; i++) {
        float y = floorf(BAR_H + i * LIST_ROW_H - app->packScroll.position);
        if (y < -LIST_ROW_H || y > SCREEN_H)
            continue;
        bool selected = i == app->packSelected;
        C2D_DrawRectSolid(8, y + 2, 0.5f, BOTTOM_W - 16, LIST_ROW_H - 4, selected ? CLR_SELECTED : CLR_BLANK);
        char name[40];
        snprintf(name, sizeof name, "%.*s", (int)strlen(app->packs[i]) - 8, app->packs[i]);
        for (char *c = name; *c; c++)
            if (*c == '-')
                *c = ' ';
        drawText(name, 18, y + 10, 0.6f, selected ? COLOR(0, 0, 0) : CLR_TEXT, 0);
    }
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, BAR_H, CLR_BAR);
    drawText("Games", 6, 2, 0.5f, CLR_TEXT, 0);
}

// --- Cards ---

static const PackCard *selectedCard(const App *app)
{
    return app->shownCount ? &app->game.pack.cards[app->shown[app->selected]] : NULL;
}

// The image on the current side of the selected card, and the id of its back if it is a named one.
static u32 sideImage(const App *app, const PackCard *card, const char **backName)
{
    *backName = NULL;
    if (app->side == 0)
        return card->image;
    const Pack *pack = &app->game.pack;
    int side = 0;
    for (u32 i = 0; i < pack->cardCount; i++) {
        const PackCard *other = &pack->cards[i];
        if (other->row != card->row || ++side != app->side)
            continue;
        if (other->back == PACK_NONE)
            return app->game.cardBack;
        *backName = packString(pack, pack->backs[other->back].id);
        return pack->backs[other->back].image;
    }
    return PACK_NONE;
}

static int sideCount(const App *app, const PackCard *card)
{
    int count = 1;
    for (u32 i = 0; i < app->game.pack.cardCount; i++)
        count += app->game.pack.cards[i].row == card->row;
    return count;
}

static void askSearch(App *app)
{
    SwkbdState keyboard;
    char text[sizeof app->search];
    swkbdInit(&keyboard, SWKBD_TYPE_NORMAL, 2, sizeof text - 1);
    swkbdSetHintText(&keyboard, "Card name (empty for all)");
    swkbdSetInitialText(&keyboard, app->search);
    if (swkbdInputText(&keyboard, text, sizeof text) == SWKBD_BUTTON_CONFIRM) {
        strcpy(app->search, text);
        applySearch(app);
    }
}

static void selectCard(App *app, int index)
{
    if (index < 0)
        index = 0;
    if (index >= app->shownCount)
        index = app->shownCount - 1;
    if (index < 0 || index == app->selected)
        return;
    app->selected = index;
    app->side = 0;
    app->panY = 0;
}

static void updateCards(App *app, const Input *input)
{
    if (input->down & KEY_B) {
        if (app->large) {
            app->large = false;
        } else if (app->search[0]) {
            app->search[0] = '\0';
            applySearch(app);
        } else {
            closeGame(app);
            return;
        }
    }
    if (input->down & KEY_X) {
        askSearch(app);
        return;
    }
    if (input->down & KEY_A) {
        app->large = !app->large;
        app->panY = 0;
    }
    const PackCard *card = selectedCard(app);
    if ((input->down & KEY_Y) && card)
        app->side = (app->side + 1) % sideCount(app, card);

    float rowH = app->thumbH + GAP, view = SCREEN_H - BAR_H;
    int page = (int)(view / rowH) * COLUMNS;
    if (page < COLUMNS)
        page = COLUMNS;
    int before = app->selected;
    if (input->repeat & KEY_DRIGHT)
        selectCard(app, app->selected + 1);
    if (input->repeat & KEY_DLEFT)
        selectCard(app, app->selected - 1);
    if ((input->repeat & KEY_DDOWN) && app->selected + COLUMNS < app->shownCount)
        selectCard(app, app->selected + COLUMNS);
    if ((input->repeat & KEY_DUP) && app->selected >= COLUMNS)
        selectCard(app, app->selected - COLUMNS);
    if (input->repeat & KEY_R)
        selectCard(app, app->selected + page);
    if (input->repeat & KEY_L)
        selectCard(app, app->selected - page);
    if (app->selected != before)
        scrollShow(&app->scroll, app->selected / COLUMNS * rowH, rowH + GAP, view);

    float stick = abs(input->circle.dy) > 20 ? input->circle.dy / 20.0f : 0;
    if (app->large)
        app->panY += stick;
    else if (stick != 0)
        app->scroll.position -= stick;

    int rows = (app->shownCount + COLUMNS - 1) / COLUMNS;
    if (scrollTouch(&app->scroll, input, rows * rowH + GAP - view) && app->scroll.startY >= BAR_H) {
        int row = (app->scroll.startY - BAR_H + app->scroll.position) / rowH;
        int index = row * COLUMNS + app->scroll.startX / COLUMN_W;
        if (index < app->shownCount)
            selectCard(app, index);
    }
}

// Draws an image over the given area. Returns false if it is not loaded yet.
static bool drawImage(u32 image, ImageKind kind, float x, float y, float width, float height)
{
    C2D_Image loaded;
    if (!imageGet(image, kind, &loaded))
        return false;
    C2D_DrawImageAt(loaded, x, y, 0.5f, NULL, width / loaded.subtex->width, height / loaded.subtex->height);
    return true;
}

static void drawCardsTop(App *app)
{
    const PackCard *card = selectedCard(app);
    if (!card) {
        drawText("No cards match", 20, 20, 0.7f, CLR_TEXT, 0);
        drawText("X: search again   B: show all", 20, 212, 0.5f, CLR_DIM, 0);
        return;
    }

    const Game *game = &app->game;
    const Pack *pack = &game->pack;
    const char *backName;
    u32 image = sideImage(app, card, &backName);

    float boxW = app->large ? 384 : 232, boxH = app->large ? 512 : 232;
    float scale = fminf(boxW / game->cardWidth, boxH / game->cardHeight);
    if (app->large) // one texture pixel per screen pixel
        scale = fminf(scale, game->cardWidth > game->cardHeight ? 512 / game->cardWidth : 256 / game->cardWidth);
    float width = roundf(game->cardWidth * scale), height = roundf(game->cardHeight * scale);
    float x = app->large ? floorf((TOP_W - width) / 2) : 4, y = floorf((SCREEN_H - height) / 2);
    if (app->large && height > SCREEN_H - 8) {
        // Starts at the top of the card; pushing the stick down moves on to the rest.
        app->panY = fminf(0, fmaxf(SCREEN_H - 8 - height, app->panY));
        y = floorf(4 + app->panY);
    }
    if (!drawImage(image, IMAGE_ZOOM, x, y, width, height) && !drawImage(image, IMAGE_THUMB, x, y, width, height))
        C2D_DrawRectSolid(x, y, 0.5f, width, height, CLR_BLANK);
    if (app->large)
        return;

    float textX = x + width + 12, textW = TOP_W - textX - 6;
    float textY = drawText(packString(pack, card->name), textX, 8, 0.65f, CLR_TEXT, textW);
    textY = drawText(packString(pack, pack->sets[card->set].name), textX, textY + 2, 0.42f, CLR_DIM, textW) + 6;
    for (u32 i = 0; i < game->propertyCount && textY < 170; i++) {
        const char *value = packProperty(pack, card, i);
        if (!*value)
            continue;
        textY = drawText(game->properties[i], textX, textY, 0.4f, CLR_DIM, 0);
        textY = drawText(value, textX, textY - 2, 0.5f, CLR_TEXT, textW) + 2;
    }
    if (backName)
        drawText(backName, textX, 190, 0.42f, CLR_SELECTED, 0);
    drawText("A: large  Y: turn over\nX: search  B: back", textX, 206, 0.42f, CLR_DIM, 0);
}

static void drawCardsBottom(App *app)
{
    const Pack *pack = &app->game.pack;
    float rowH = app->thumbH + GAP;
    int first = (int)(app->scroll.position / rowH) * COLUMNS;
    int rows = (int)((SCREEN_H - BAR_H) / rowH) + 2;

    for (int i = first; i < first + rows * COLUMNS && i < app->shownCount; i++) {
        float x = i % COLUMNS * COLUMN_W + floorf((COLUMN_W - app->thumbW) / 2);
        float y = floorf(BAR_H + GAP + i / COLUMNS * rowH - app->scroll.position);
        if (i == app->selected)
            C2D_DrawRectSolid(x - 3, y - 3, 0.5f, app->thumbW + 6, app->thumbH + 6, CLR_SELECTED);
        if (!drawImage(pack->cards[app->shown[i]].image, IMAGE_THUMB, x, y, app->thumbW, app->thumbH))
            C2D_DrawRectSolid(x, y, 0.5f, app->thumbW, app->thumbH, CLR_BLANK);
    }

    // Load the next and previous screens ahead of scrolling.
    C2D_Image ignored;
    for (int i = first - rows * COLUMNS; i < first + 2 * rows * COLUMNS; i++)
        if ((i < first || i >= first + rows * COLUMNS) && i >= 0 && i < app->shownCount)
            imageGet(pack->cards[app->shown[i]].image, IMAGE_THUMB, &ignored);

    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, BAR_H, CLR_BAR);
    char title[160];
    if (app->search[0])
        snprintf(title, sizeof title, "%s: \"%s\", %d cards", app->game.name, app->search, app->shownCount);
    else
        snprintf(title, sizeof title, "%s: %d cards", app->game.name, app->shownCount);
    drawText(title, 6, 2, 0.5f, CLR_TEXT, 0);
}

// --- Statistics ---

typedef struct {
    u64 last;
    int frames, late;
    float worst;
    char text[160];
} Stats;

static void updateStats(Stats *stats)
{
    u64 now = svcGetSystemTick();
    float ms = (now - stats->last) / (float)CPU_TICKS_PER_MSEC;
    stats->last = now;
    stats->frames++;
    if (ms > 17.5f)
        stats->late++;
    if (ms > stats->worst)
        stats->worst = ms;
    if (stats->frames < 120)
        return;
    snprintf(stats->text, sizeof stats->text,
             "last 120 frames: %d late, worst %.1f ms\nCPU %.1f ms  GPU %.1f ms  last load %lu ms\n"
             "free: %lu KB for textures, %lu KB other",
             stats->late, stats->worst, C3D_GetProcessingTime(), C3D_GetDrawingTime(), imagesLastLoadMs(),
             linearSpaceFree() / 1024, (envGetHeapSize() - (u32)mallinfo().uordblks) / 1024);
    stats->frames = stats->late = 0;
    stats->worst = 0;
}

// --- Main ---

static void run(App *app, C3D_RenderTarget *top, C3D_RenderTarget *bottom)
{
    static Stats stats;
    findPacks(app);
    while (aptMainLoop() && !app->quit) {
        Input input;
        inputRead(&input);
        if (input.down & KEY_START)
            break;
        if (input.down & KEY_SELECT)
            app->stats = !app->stats;
        if (app->open)
            updateCards(app, &input);
        else
            updateList(app, &input);
        updateStats(&stats);

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        imagesBeginFrame();
        C2D_TextBufClear(s_text);

        C2D_TargetClear(top, CLR_TABLE);
        C2D_SceneBegin(top);
        if (app->open)
            drawCardsTop(app);
        else
            drawListTop(app);
        if (app->stats) {
            C2D_DrawRectSolid(0, 0, 0.5f, TOP_W, 44, C2D_Color32(0, 0, 0, 0xC0));
            drawText(stats.text, 4, 2, 0.42f, CLR_TEXT, 0);
        }

        C2D_TargetClear(bottom, CLR_TABLE);
        C2D_SceneBegin(bottom);
        if (app->open)
            drawCardsBottom(app);
        else
            drawListBottom(app);
        C3D_FrameEnd(0);
        if (!selfTestFrame())
            break;
    }
    closeGame(app);
}

int main(void)
{
    osSetSpeedupEnable(true); // New 3DS/2DS: 804 MHz + L2 cache
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    hidSetRepeatParameters(20, 5);

    C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget *bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    s_text = C2D_TextBufNew(4096);
    if (top && bottom && s_text && imagesInit())
        run(&s_app, top, bottom);
    imagesExit();

    if (s_text)
        C2D_TextBufDelete(s_text);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
