// SPDX-License-Identifier: MIT

#include "menu.h"

#include "game.h"
#include "images.h"
#include "settings.h"
#include "ui.h"
#include "version.h" // written by the Makefile

#include <dirent.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_GAMES 64

#define CARD_SPACING 128 // from one card to the next
#define CARD_Y 76        // center
#define CARD_W 100       // the selected card fits this
#define CARD_H 128
#define SIDE_SCALE 0.68f // of the cards next to it
#define BUTTON_Y 152 // two rows
#define BUTTON_H 29
#define ROW_H 32
#define FOOTER_Y 216
#define TAP_DISTANCE 6
#define SWIPE_DISTANCE 24

typedef struct {
    char file[MENU_PATH];
    GameCover cover; // without images if the pack is damaged
} MenuGame;

static MenuGame s_games[MAX_GAMES];
static int s_count, s_selected;
static float s_slide; // how far the cards are to the right of their place, in cards
static char s_message[128];
static char s_language[16]; // of the names

static struct {
    bool active, dragging;
    int startX, startY, lastX, startSelected;
} s_touch;

// --- Games ---

static int compareGames(const void *a, const void *b)
{
    const MenuGame *gameA = a, *gameB = b;
    int order = strcasecmp(gameA->cover.name, gameB->cover.name);
    return order ? order : strcasecmp(gameA->file, gameB->file);
}

// Images are numbered by game: the card back, then the banner.
static u32 cardBackImage(int game)
{
    return s_games[game].cover.hasCardBack ? (u32)game * 2 : PACK_NONE;
}

static u32 bannerImage(int game)
{
    return s_games[game].cover.hasBanner ? (u32)game * 2 + 1 : PACK_NONE;
}

// Opens the pack for each image, instead of keeping up to MAX_GAMES files open.
static size_t readCoverImage(void *games, u32 image, bool zoom, void *buffer, size_t capacity)
{
    const MenuGame *game = &((const MenuGame *)games)[image / 2];
    char path[MENU_PATH];
    snprintf(path, sizeof path, MENU_DIR "/%.200s", game->file);
    Pack pack = {
        .file = fopen(path, "rb"),
        .images = image % 2 ? &game->cover.banner : &game->cover.cardBack,
        .imageCount = 1,
        .thumbs = game->cover.thumbs,
        .zooms = game->cover.zooms,
    };
    if (!pack.file)
        return 0;
    size_t length = packReadImage(&pack, 0, zoom, buffer, capacity);
    fclose(pack.file);
    return length;
}

void menuLoadImages(void)
{
    if (strcmp(s_language, settingsLanguage()) != 0) {
        menuFindGames(); // also calls this again
        return;
    }
    imagesSetSource(readCoverImage, s_games);
}

static void nameFromFile(GameCover *cover, const char *file)
{
    size_t length = strlen(file) - 8; // without the extension
    if (length >= sizeof cover->name)
        length = sizeof cover->name - 1;
    for (size_t i = 0; i < length; i++)
        cover->name[i] = file[i] == '-' ? ' ' : file[i];
    cover->name[length] = '\0';
}

void menuFindGames(void)
{
    char selected[MENU_PATH] = "";
    if (s_selected < s_count)
        strcpy(selected, s_games[s_selected].file);
    snprintf(s_language, sizeof s_language, "%s", settingsLanguage());
    imagesSetSource(NULL, NULL); // the worker thread reads s_games
    s_count = 0;
    s_slide = 0;
    s_touch.active = false;
    s_message[0] = '\0';
    DIR *directory = opendir(MENU_DIR);
    if (!directory) {
        menuSetMessage("The SD card cannot be read");
        return;
    }
    struct dirent *entry;
    while (s_count < MAX_GAMES && (entry = readdir(directory))) {
        size_t length = strlen(entry->d_name);
        if (length <= 8 || length > 200 || entry->d_name[0] == '.' ||
            strcasecmp(entry->d_name + length - 8, ".cgspack") != 0)
            continue;
        MenuGame *game = &s_games[s_count++];
        strcpy(game->file, entry->d_name);
        char path[MENU_PATH];
        snprintf(path, sizeof path, MENU_DIR "/%.200s", game->file);
        // A damaged pack is still listed. Opening it says what is wrong.
        if (gameReadCover(&game->cover, path, s_language)) {
            memset(&game->cover, 0, sizeof game->cover);
            game->cover.cardWidth = 2.5f;
            game->cover.cardHeight = 3.5f;
        }
        if (!game->cover.name[0])
            nameFromFile(&game->cover, game->file);
    }
    closedir(directory);
    qsort(s_games, s_count, sizeof *s_games, compareGames);
    s_selected = 0;
    for (int i = 0; i < s_count; i++)
        if (strcmp(s_games[i].file, selected) == 0)
            s_selected = i;
    menuLoadImages();
}

int menuCount(void)
{
    return s_count;
}

int menuSelected(void)
{
    return s_selected;
}

void menuSelect(int game)
{
    s_selected = game;
    s_slide = 0;
    s_message[0] = '\0';
}

int menuFind(const char *id)
{
    for (int i = -1; i < s_count; i++) {
        int game = i < 0 ? s_selected : i;
        if (game < s_count && *id && strcmp(s_games[game].cover.id, id) == 0)
            return game;
    }
    return -1;
}

int menuFindUrl(const char *url)
{
    for (int i = 0; i < s_count; i++)
        if (*url && strcmp(s_games[i].cover.url, url) == 0)
            return i;
    return -1;
}

const char *menuUrl(int game)
{
    return s_games[game].cover.url;
}

const char *menuName(int game)
{
    return s_games[game].cover.name;
}

const char *menuFile(int game)
{
    return s_games[game].file;
}

void menuSetMessage(const char *message)
{
    snprintf(s_message, sizeof s_message, "%s", message);
}

// --- Input ---

// The game some places to the right of the selected one. The carousel goes round.
static int gameAt(int offset)
{
    return ((s_selected + offset) % s_count + s_count) % s_count;
}

// Selects the next (1) or previous (-1) game. The cards stay where they are, then slide over.
static void step(int direction)
{
    if (s_count < 2)
        return;
    s_selected = gameAt(direction);
    s_slide = fmaxf(-1.5f, fminf(1.5f, s_slide + direction));
    s_message[0] = '\0';
}

static MenuChoice tap(int x, int y)
{
    if (y >= FOOTER_Y)
        return MENU_GAMES;
    if (y >= BUTTON_Y + ROW_H)
        return x < BOTTOM_W / 2 ? MENU_BROWSE : MENU_MULTIPLAYER;
    if (y >= BUTTON_Y)
        return x < BOTTOM_W / 2 ? MENU_EDIT : MENU_PLAY;
    if (abs(x - BOTTOM_W / 2) <= CARD_W / 2)
        return MENU_PLAY;
    step(x < BOTTOM_W / 2 ? -1 : 1);
    return MENU_NONE;
}

static MenuChoice updateTouch(const Input *input)
{
    if (input->down & KEY_TOUCH) {
        s_touch.active = true;
        s_touch.dragging = false;
        s_touch.startX = s_touch.lastX = input->touch.px;
        s_touch.startY = input->touch.py;
        s_touch.startSelected = s_selected;
        return MENU_NONE;
    }
    if (!s_touch.active)
        return MENU_NONE;

    if (input->held & KEY_TOUCH) {
        int x = input->touch.px;
        if (abs(x - s_touch.startX) > TAP_DISTANCE && s_touch.startY < BUTTON_Y && s_count > 1)
            s_touch.dragging = true;
        if (s_touch.dragging) {
            s_slide += (float)(x - s_touch.lastX) / CARD_SPACING;
            if (s_slide > 0.5f)
                step(-1);
            else if (s_slide < -0.5f)
                step(1);
        }
        s_touch.lastX = x;
        return MENU_NONE;
    }

    s_touch.active = false;
    if (!s_touch.dragging)
        return tap(s_touch.startX, s_touch.startY);
    // A short swipe also moves on by one game.
    int moved = s_touch.lastX - s_touch.startX;
    if (s_selected == s_touch.startSelected && abs(moved) >= SWIPE_DISTANCE && abs(moved) < CARD_SPACING)
        step(moved < 0 ? 1 : -1);
    return MENU_NONE;
}

MenuChoice menuUpdate(const Input *input)
{
    if (input->down & KEY_START) {
        s_touch.active = false;
        return MENU_GAMES;
    }
    if (s_count == 0) // all there is to do is to add some
        return input->down & (KEY_A | KEY_Y | KEY_TOUCH) ? MENU_GAMES : MENU_NONE;

    MenuChoice choice = updateTouch(input);
    if (!s_touch.active) {
        if (input->repeat & (KEY_RIGHT | KEY_R))
            step(1);
        else if (input->repeat & (KEY_LEFT | KEY_L))
            step(-1);
    }
    if (!(s_touch.active && s_touch.dragging)) {
        s_slide *= 0.8f; // about a quarter of a second
        if (fabsf(s_slide) < 0.005f)
            s_slide = 0;
    }
    if (input->down & KEY_A)
        choice = MENU_PLAY;
    else if (input->down & KEY_Y)
        choice = MENU_BROWSE;
    else if (input->down & KEY_X)
        choice = MENU_EDIT;
    else if (input->down & KEY_B)
        choice = MENU_MULTIPLAYER;
    if (choice != MENU_NONE)
        s_touch.active = false;
    return choice;
}

// --- Drawing ---

// As large as fits on the screen.
static bool drawBanner(u32 image)
{
    C2D_Image loaded;
    ImageKind kind = IMAGE_ZOOM;
    if (!imageGet(image, kind, &loaded)) {
        kind = IMAGE_THUMB; // sooner loaded
        if (!imageGet(image, kind, &loaded))
            return false;
    }
    float height = SCREEN_H - 24; // leaves room for the last line
    float scale = fminf((float)TOP_W / loaded.subtex->width, height / loaded.subtex->height);
    float w = roundf(loaded.subtex->width * scale), h = roundf(loaded.subtex->height * scale);
    return drawImage(image, kind, floorf((TOP_W - w) / 2), floorf((height - h) / 2), w, h);
}

void menuDrawCover(int game)
{
    if (!drawBanner(bannerImage(game)) && !s_games[game].cover.hasBanner)
        drawText(s_games[game].cover.name, 20, 80, 0.9f, CLR_GOLD, TOP_W - 40);
}

void menuDrawTop(void)
{
    drawBackground(TOP_W, 0, SCREEN_H);
    if (s_count == 0) {
        drawText("Card Game Simulator", 20, 20, 0.9f, CLR_GOLD, 0);
        drawText("No games found. Press A to download one. You can also send a game pack with CGS Receiver, or copy "
                 "it to the cgs-3ds folder on the SD card.",
                 20, 70, 0.6f, CLR_TEXT, TOP_W - 40);
    } else {
        menuDrawCover(s_selected);
    }
    if (s_message[0]) {
        C2D_DrawRectSolid(0, 180, 0.5f, TOP_W, 36, CLR_MAROON_DARK);
        drawTextCentered(s_message, TOP_W / 2, 198, 0.55f, CLR_TEXT);
    }
    drawText("START: games", 8, 219, 0.45f, CLR_GOLD_DARK, 0);
    drawTextRight("VERSION " APP_VERSION, TOP_W - 8, 226, 0.45f, CLR_GOLD_DARK);
}

static void drawCard(int game, float position)
{
    const GameCover *cover = &s_games[game].cover;
    float fit = fminf(CARD_W / cover->cardWidth, CARD_H / cover->cardHeight);
    float scale = fit * (1 - (1 - SIDE_SCALE) * fminf(1, fabsf(position)));
    float width = cover->cardWidth * scale, height = cover->cardHeight * scale;
    float centerX = BOTTOM_W / 2 + position * CARD_SPACING;
    float x = centerX - width / 2, y = CARD_Y - height / 2;
    if (x >= BOTTOM_W || x + width <= 0)
        return;
    u32 image = cardBackImage(game);
    // Thumbnails are about as large as the cards at the sides.
    if (fabsf(position) < 0.6f && drawImage(image, IMAGE_ZOOM, x, y, width, height))
        return;
    if (drawImage(image, IMAGE_THUMB, x, y, width, height))
        return;
    C2D_DrawRectSolid(x, y, 0.5f, width, height, CLR_GOLD_DARK);
    C2D_DrawRectSolid(x + 2, y + 2, 0.5f, width - 4, height - 4, CLR_MAROON);
    if (image == PACK_NONE)
        drawText(cover->name, x + 6, y + 8, 0.45f, CLR_GOLD, width - 12);
}

void menuDrawBottom(void)
{
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    if (s_count == 0) {
        drawButton("A: Add games", 60, 102, BOTTOM_W - 120, 36, true);
        return;
    }

    if (s_count == 1) {
        drawCard(0, 0);
    } else {
        for (int offset = 3; offset > 0; offset--) { // the selected card last, on top
            drawCard(gameAt(-offset), -offset + s_slide);
            drawCard(gameAt(offset), offset + s_slide);
        }
        drawCard(s_selected, s_slide);
        drawTextCentered("L", 10, 10, 0.45f, CLR_GOLD_DARK);
        drawTextCentered("R", BOTTOM_W - 10, 10, 0.45f, CLR_GOLD_DARK);
    }

    const float width = BOTTOM_W / 2 - 3, right = BOTTOM_W / 2 + 1;
    drawButton("X: Deck Editor", 2, BUTTON_Y, width, BUTTON_H, false);
    drawButton("A: Single-player", right, BUTTON_Y, width, BUTTON_H, false);
    drawButton("Y: Cards Explorer", 2, BUTTON_Y + ROW_H, width, BUTTON_H, false);
    drawButton("B: Multiplayer", right, BUTTON_Y + ROW_H, width, BUTTON_H, false);
    C2D_DrawRectangle(0, FOOTER_Y, 0.5f, BOTTOM_W, SCREEN_H - FOOTER_Y, CLR_GOLD, CLR_GOLD, CLR_GOLD_DARK,
                      CLR_GOLD_DARK);
    drawTextCentered(s_games[s_selected].cover.name, BOTTOM_W / 2, (FOOTER_Y + SCREEN_H) / 2, 0.55f, CLR_MAROON);
    for (int i = 0; i < 3; i++) // the bar opens a list
        C2D_DrawRectSolid(BOTTOM_W - 24, FOOTER_Y + 6 + i * 5, 0.5f, 14, 2, CLR_MAROON);
}
