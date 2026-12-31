// SPDX-License-Identifier: MIT
//
// Switches between the main menu (menu.c), the card table (play.c), and the cards of a game
// (explorer.c) or its decks (editor.c).

#include "decks.h"
#include "editor.h"
#include "explorer.h"
#include "games.h"
#include "game.h"
#include "images.h"
#include "input.h"
#include "lobby.h"
#include "menu.h"
#include "online.h"
#include "play.h"
#include "save.h"
#include "settings.h"
#include "ui.h"

#include <malloc.h>
#include <sys/stat.h>

#ifdef SELFTEST
#define SAVE_DIR MENU_DIR "/selftest" // away from real games
#define SETTINGS SAVE_DIR "/settings.json"
#define DECKS_DIR SAVE_DIR "/decks"
#else
#define SAVE_DIR MENU_DIR "/saves"
#define SETTINGS MENU_DIR "/settings.json"
#define DECKS_DIR MENU_DIR "/decks"
#endif

typedef enum { TABLE, EXPLORER, EDITOR } Screen;

typedef struct {
    bool stats;
    bool open; // whether a game is
    Screen screen; // of the open game
    bool lobby;    // the Multiplayer menu is open, or was when the game started
    bool managing; // the games, over the main menu or the Cards Explorer
    char decks[MENU_PATH]; // folder of the open game's decks
    Game game;
} App;

static App s_app;

static void gamePaths(int game, char path[MENU_PATH], char save[MENU_PATH])
{
    snprintf(path, MENU_PATH, MENU_DIR "/%.200s", menuFile(game));
    snprintf(save, MENU_PATH, SAVE_DIR "/%.200s.save", menuFile(game));
}

static void decksPath(int game, char path[MENU_PATH])
{
    snprintf(path, MENU_PATH, DECKS_DIR "/%.200s", menuFile(game));
}

// Returns NULL, or a message saying why it cannot be opened.
static const char *openGame(App *app, Screen screen)
{
    char path[MENU_PATH], save[MENU_PATH];
    gamePaths(menuSelected(), path, save);
    decksPath(menuSelected(), app->decks);
    const char *error = gameOpen(&app->game, path, settingsLanguage());
    if (!error) {
        if (app->lobby && !onlineClient())
            error = onlineHost(&app->game);
        if (!error)
            error = screen == TABLE    ? playStart(&app->game, save, app->decks)
                    : screen == EDITOR ? editorOpen(&app->game, app->decks)
                                       : explorerOpen(&app->game);
        if (error) {
            onlineLeave();
            gameClose(&app->game);
        }
    }
    menuSetMessage(error ? error : "");
    if (error)
        return error;
    app->open = true;
    app->screen = screen;
    imagesSetPack(&app->game.pack);
    return NULL;
}

static void closeGame(App *app)
{
    if (!app->open)
        return;
    if (app->screen == TABLE)
        playClose();
    else if (app->screen == EDITOR)
        editorClose();
    else
        explorerClose();
    menuLoadImages(); // stops using the pack
    onlineLeave();    // which may be hosted with it
    gameClose(&app->game);
    app->open = false;
}

// --- Games Management ---

static void manageGames(App *app)
{
    menuLoadImages(); // instead of those of the pack
    app->managing = true;
    gamesOpen();
}

static void stopManaging(App *app)
{
    app->managing = false;
    if (app->open)
        imagesSetPack(&app->game.pack);
}

static void selectGame(App *app, int game)
{
    app->managing = false;
    if (game == menuSelected()) {
        stopManaging(app);
        return;
    }
    bool browsing = app->open;
    closeGame(app);
    menuSelect(game);
    if (browsing)
        openGame(app, EXPLORER); // if this fails, the main menu says why
}

static void deleteGame(App *app, int game)
{
    char path[MENU_PATH], save[MENU_PATH], decks[MENU_PATH];
    gamePaths(game, path, save);
    decksPath(game, decks);
    if (game == menuSelected())
        closeGame(app);
    bool deleted = remove(path) == 0;
    if (deleted) {
        saveDelete(save);
        decksDeleteAll(decks);
    }
    menuFindGames();
    menuSetMessage(deleted ? "" : "The game could not be deleted");
    if (!deleted)
        stopManaging(app);
}

static void updateGames(App *app, const Input *input)
{
    switch (gamesUpdate(input)) {
    case GAMES_OPEN:
        break;
    case GAMES_CLOSED:
        stopManaging(app);
        break;
    case GAMES_SELECT:
        selectGame(app, gamesFocused());
        break;
    case GAMES_DELETE:
        deleteGame(app, gamesFocused());
        break;
    }
}

// --- Multiplayer ---

static void enterLobby(App *app)
{
    app->lobby = true;
    lobbyOpen("");
}

static void leaveLobby(App *app)
{
    app->lobby = false;
    lobbyClose();
    networkClose();
}

static void updateLobby(App *app, const Input *input)
{
    LobbyResult result = lobbyUpdate(input);
    if (result == LOBBY_OPEN)
        return;
    if (result == LOBBY_CLOSED) {
        leaveLobby(app);
        return;
    }
    if (result == LOBBY_JOIN)
        menuSelect(menuFind(onlineClient()->gameId));
    lobbyClose();
    const char *error = openGame(app, TABLE);
    menuSetMessage("");
    if (error) {
        onlineLeave();
        lobbyOpen(error);
    }
}

// Back to the Multiplayer menu, which tells why the game has ended if the player did not leave.
static void leaveTable(App *app)
{
    char message[sizeof onlineClient()->message] = "";
    if (onlineClient())
        snprintf(message, sizeof message, "%s", onlineClient()->message);
    closeGame(app);
    if (app->lobby)
        lobbyOpen(message);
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
    mkdir(MENU_DIR, 0777);
    mkdir(SAVE_DIR, 0777);
    mkdir(DECKS_DIR, 0777);
    settingsLoad(SETTINGS);
    menuFindGames();
    while (aptMainLoop()) {
        Input input;
        inputRead(&input);
        if (input.down & KEY_SELECT)
            app->stats = !app->stats;
        if (app->managing) {
            updateGames(app, &input);
        } else if (app->open && app->screen == TABLE) {
            if (!playUpdate(&input))
                leaveTable(app);
        } else if (app->open && app->screen == EDITOR) {
            if (!editorUpdate(&input))
                closeGame(app);
        } else if (app->open) {
            ExplorerResult result = explorerUpdate(&input);
            if (result == EXPLORER_GAMES)
                manageGames(app);
            else if (result == EXPLORER_CLOSED)
                closeGame(app);
        } else if (app->lobby) {
            updateLobby(app, &input);
        } else {
            MenuChoice choice = menuUpdate(&input);
            if (choice == MENU_GAMES)
                manageGames(app);
            else if (choice == MENU_MULTIPLAYER)
                enterLobby(app);
            else if (choice != MENU_NONE)
                openGame(app, choice == MENU_PLAY ? TABLE : choice == MENU_EDIT ? EDITOR : EXPLORER);
        }
        updateStats(&stats);

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        imagesBeginFrame();
        uiBeginFrame();

        C2D_TargetClear(top, CLR_PANEL);
        C2D_SceneBegin(top);
        if (app->managing)
            gamesDrawTop();
        else if (app->open && app->screen == TABLE)
            playDrawTop();
        else if (app->open && app->screen == EDITOR)
            editorDrawTop();
        else if (app->open)
            explorerDrawTop();
        else if (app->lobby)
            lobbyDrawTop();
        else
            menuDrawTop();
        if (app->stats) {
            C2D_DrawRectSolid(0, 0, 0.5f, TOP_W, 44, C2D_Color32(0, 0, 0, 0xC0));
            drawText(stats.text, 4, 2, 0.42f, CLR_TEXT, 0);
        }

        C2D_TargetClear(bottom, CLR_PANEL);
        C2D_SceneBegin(bottom);
        if (app->managing)
            gamesDrawBottom();
        else if (app->open && app->screen == TABLE)
            playDrawBottom();
        else if (app->open && app->screen == EDITOR)
            editorDrawBottom();
        else if (app->open)
            explorerDrawBottom();
        else if (app->lobby)
            lobbyDrawBottom();
        else
            menuDrawBottom();
        C3D_FrameEnd(0);
        if (!selfTestFrame())
            break;
    }
    closeGame(app);
    leaveLobby(app);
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
    if (top && bottom && uiInit() && imagesInit())
        run(&s_app, top, bottom);
    imagesExit();

    uiExit();
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
