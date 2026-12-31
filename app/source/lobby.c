// SPDX-License-Identifier: MIT

#include "lobby.h"

#include "list.h"
#include "menu.h"
#include "online.h"
#include "settings.h"

#include <string.h>

#define MAX_FOUND 16
#define ASK_INTERVAL 2000 // milliseconds
#define FOUND_TIME 7000   // until a game that no longer answers is left out

enum { HOST, ADDRESS, NAME, RETRY, FOUND }; // rows; those of games that were found are counted from the last one

static struct {
    List list;
    int finder; // socket, or -1
    LanGame found[MAX_FOUND];
    int foundCount;
    u32 asked;
    bool connecting; // to a host
    char message[160];
    char address[32]; // that was entered
} s = {.finder = -1};

static void setMessage(const char *message)
{
    snprintf(s.message, sizeof s.message, "%s", message);
}

void lobbyOpen(const char *message)
{
    char address[sizeof s.address];
    strcpy(address, s.address);
    memset(&s, 0, sizeof s);
    strcpy(s.address, address);
    s.finder = -1;
    setMessage(message);
    listStart(&s.list, "", 1);
    networkOpen();
}

void lobbyClose(void)
{
    linkCloseSocket(s.finder);
    s.finder = -1;
}

// --- Finding games ---

static void findGames(void)
{
    if (s.finder < 0) {
        s.finder = lanOpen(0);
        s.asked = linkTime() - ASK_INTERVAL;
    }
    u32 now = linkTime();
    if (now - s.asked >= ASK_INTERVAL) {
        lanAsk(s.finder);
        s.asked = now;
    }
    LanGame game;
    while (lanHear(s.finder, &game)) {
        int i = 0;
        while (i < s.foundCount && (s.found[i].address != game.address || s.found[i].port != game.port))
            i++;
        if (i == MAX_FOUND)
            continue;
        if (i == s.foundCount)
            s.foundCount++;
        s.found[i] = game;
    }
    now = linkTime();
    for (int i = s.foundCount - 1; i >= 0; i--)
        if (now - s.found[i].heard > FOUND_TIME)
            memmove(&s.found[i], &s.found[i + 1], (--s.foundCount - i) * sizeof *s.found);
}

// Lists everything again, but keeps what is focused.
static void listAll(void)
{
    int id = s.list.focus < s.list.count ? s.list.rows[s.list.focus].id : HOST;
    Scroll scroll = s.list.scroll;
    NetworkState network = networkUpdate();
    listStart(&s.list, "Multiplayer", 1);
    if (network == NETWORK_READY) {
        listAdd(&s.list, HOST, "Host %s", menuName(menuSelected()));
        for (int i = 0; i < s.foundCount; i++) {
            const LanGame *game = &s.found[i];
            int installed = menuFind(game->gameId);
            listAdd(&s.list, FOUND + i, "Join %s: %s (%d/%d)%s", game->hostName,
                    installed < 0 ? game->gameName : menuName(installed), game->players, game->maxPlayers,
                    installed < 0 ? ", not installed" : "");
        }
        listAdd(&s.list, ADDRESS, "Enter the address of a host...");
    } else if (network == NETWORK_FAILED) {
        listAdd(&s.list, RETRY, "Try to connect again");
    }
    listAdd(&s.list, NAME, "Player name: %s", g_settings.playerName);
    for (int i = 0; i < s.list.count; i++)
        if (s.list.rows[i].id == id)
            s.list.focus = i;
    s.list.scroll = scroll;
}

// --- Input ---

static void connectTo(u32 address, u16 port)
{
    const char *error = onlineConnect(address, port);
    setMessage(error ? error : "");
    s.connecting = !error;
}

static void enterAddress(void)
{
    u32 address;
    u16 port;
    char text[sizeof s.address];
    if (!s.address[0]) { // most likely in the same network
        snprintf(s.address, sizeof s.address, "%s", networkAddress());
        char *last = strrchr(s.address, '.');
        if (last)
            last[1] = '\0';
    }
    strcpy(text, s.address);
    if (!inputText("Address, such as 192.168.0.5", text, sizeof text, false))
        return;
    strcpy(s.address, text);
    if (networkParse(text, &address, &port))
        connectTo(address, port);
    else
        setMessage("This is not an address. The host sees it on the top screen.");
}

static LobbyResult choose(int id)
{
    s.message[0] = '\0';
    if (id == HOST)
        return LOBBY_HOST;
    if (id == ADDRESS) {
        enterAddress();
    } else if (id == NAME) {
        char name[sizeof g_settings.playerName];
        strcpy(name, g_settings.playerName);
        if (inputText("Player name", name, sizeof name, false) && *name)
            strcpy(g_settings.playerName, name);
        settingsSave();
    } else if (id == RETRY) {
        networkOpen();
    } else {
        const LanGame *game = &s.found[id - FOUND];
        if (menuFind(game->gameId) < 0)
            snprintf(s.message, sizeof s.message, "To join, first send the pack of %s to this console.", game->gameName);
        else
            connectTo(game->address, game->port);
    }
    return LOBBY_OPEN;
}

static LobbyResult updateConnecting(const Input *input)
{
    Client *client = onlineClient();
    onlineUpdate(NULL, false);
    if (client->state == CLIENT_WELCOMED) {
        s.connecting = false;
        if (menuFind(client->gameId) >= 0)
            return LOBBY_JOIN;
        snprintf(s.message, sizeof s.message, "To join, first send the pack of %s to this console.", client->gameName);
        onlineLeave();
    } else if (client->state == CLIENT_CLOSED || (input->down & (KEY_B | KEY_START | KEY_TOUCH))) {
        s.connecting = false;
        setMessage(client->message);
        onlineLeave();
    }
    return LOBBY_OPEN;
}

LobbyResult lobbyUpdate(const Input *input)
{
    if (s.connecting)
        return updateConnecting(input);
    if (networkUpdate() == NETWORK_READY)
        findGames();
    listAll();
    int chosen = listUpdate(&s.list, input);
    if (chosen == LIST_CLOSED)
        return LOBBY_CLOSED;
    return chosen >= 0 ? choose(chosen) : LOBBY_OPEN;
}

// --- Drawing ---

void lobbyDrawTop(void)
{
    char text[96] = "Connecting to Wi-Fi...";
    NetworkState network = networkUpdate();
    drawBackground(TOP_W, 0, SCREEN_H);
    drawText("Multiplayer", 20, 16, 0.9f, CLR_GOLD, 0);
    drawText("Play with up to 10 consoles in the same network. One hosts a game, and the others join it. "
             "All need this app and the pack of the game.",
             20, 56, 0.55f, CLR_TEXT, TOP_W - 40);
    if (network == NETWORK_READY)
        snprintf(text, sizeof text, "%s   Your address: %s",
                 s.foundCount == 0   ? "Looking for games..."
                 : s.foundCount == 1 ? "1 game found."
                                     : "Games found.", networkAddress());
    else if (network == NETWORK_FAILED)
        snprintf(text, sizeof text, "There is no Wi-Fi. Set it up in System Settings.");
    drawTextFit(text, 20, 132, 0.5f, CLR_GOLD, TOP_W - 40);
    if (s.message[0]) {
        C2D_DrawRectSolid(0, 156, 0.5f, TOP_W, 44, CLR_MAROON_DARK);
        drawText(s.message, 20, 162, 0.5f, CLR_TEXT, TOP_W - 40);
    }
    drawText("B: main menu", 8, 219, 0.45f, CLR_GOLD_DARK, 0);
}

void lobbyDrawBottom(void)
{
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    if (s.connecting) {
        drawTextCentered("Connecting to the host...", BOTTOM_W / 2, 100, 0.55f, CLR_TEXT);
        drawButton("B: Cancel", 100, 130, 120, 32, false);
    } else {
        listDraw(&s.list);
    }
}
