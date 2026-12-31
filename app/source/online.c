// SPDX-License-Identifier: MIT

#include "online.h"

#include "server.h"
#include "settings.h"
#include "setup.h"

#include <3ds.h>
#include <arpa/inet.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SOC_ALIGN 0x1000
#define SOC_SIZE 0x100000
#define WIFI_TIME 30000 // milliseconds

// --- Network ---

static struct {
    NetworkState state;
    bool ac;      // the service is open
    Handle event; // when Wi-Fi is connected
    acuConfig config;
    u32 *buffer;
    u64 started;
} s_network;

static bool hasWifi(void)
{
    u32 status = 0;
    return R_SUCCEEDED(ACU_GetWifiStatus(&status)) && status != 0;
}

void networkOpen(void)
{
    if (s_network.state == NETWORK_CONNECTING || s_network.state == NETWORK_READY)
        return;
    networkClose();
    aptSetSleepAllowed(false);
    s_network.state = NETWORK_CONNECTING;
    s_network.started = osGetTime();
    s_network.ac = R_SUCCEEDED(acInit());
    if (!s_network.ac || hasWifi())
        return;
    if (R_FAILED(svcCreateEvent(&s_network.event, RESET_ONESHOT)))
        s_network.event = 0;
    else if (R_FAILED(ACU_CreateDefaultConfig(&s_network.config)) ||
             R_FAILED(ACU_ConnectAsync(&s_network.config, s_network.event))) {
        svcCloseHandle(s_network.event);
        s_network.event = 0;
    }
}

NetworkState networkUpdate(void)
{
    if (s_network.state != NETWORK_CONNECTING)
        return s_network.state;
    if (s_network.event) {
        if (svcWaitSynchronization(s_network.event, 0) != 0 && osGetTime() - s_network.started < WIFI_TIME)
            return s_network.state;
        svcCloseHandle(s_network.event);
        s_network.event = 0;
    }
    s_network.buffer = memalign(SOC_ALIGN, SOC_SIZE);
    if (s_network.buffer && R_FAILED(socInit(s_network.buffer, SOC_SIZE))) {
        free(s_network.buffer);
        s_network.buffer = NULL;
    }
    s_network.state = NETWORK_READY;
    if (!s_network.buffer || !*networkAddress())
        s_network.state = NETWORK_FAILED;
    return s_network.state;
}

void networkClose(void)
{
    if (s_network.state == NETWORK_OFF)
        return;
    onlineLeave();
    if (s_network.buffer)
        socExit();
    free(s_network.buffer);
    if (s_network.event)
        svcCloseHandle(s_network.event);
    if (s_network.ac)
        acExit();
    memset(&s_network, 0, sizeof s_network);
    aptSetSleepAllowed(true);
}

const char *networkAddress(void)
{
    struct in_addr address = {.s_addr = s_network.buffer ? gethostid() : 0};
    return address.s_addr == 0 || address.s_addr == INADDR_NONE ? "" : inet_ntoa(address);
}

bool networkParse(const char *text, uint32_t *address, uint16_t *port)
{
    unsigned parts[5] = {0, 0, 0, 0, CTP_PORT};
    char after;
    int count = sscanf(text, " %3u.%3u.%3u.%3u %c%5u", &parts[0], &parts[1], &parts[2], &parts[3], &after, &parts[4]);
    if (count != 4 && !(count == 6 && after == ':'))
        return false;
    for (int i = 0; i < 4; i++)
        if (parts[i] > 255)
            return false;
    if (parts[4] < 1 || parts[4] > 65535)
        return false;
    *address = htonl(parts[0] << 24 | parts[1] << 16 | parts[2] << 8 | parts[3]);
    *port = parts[4];
    return true;
}

// --- Game ---

static Server *s_server; // if this console hosts
static Client s_client;
static bool s_playing;

const char *onlineHost(const Game *game)
{
    TableLayout layout = setupLayout(game);
    onlineLeave();
    s_server = serverOpen(game, &layout);
    if (!s_server)
        return "Not enough memory";
    if (!serverListen(s_server, CTP_PORT)) {
        onlineLeave();
        return "The network does not let others join";
    }
    memset(&s_client, 0, sizeof s_client);
    serverPair(s_server, &s_client.link);
    clientStart(&s_client);
    s_playing = true;
    for (int i = 0; i < 3 && s_client.state == CLIENT_CONNECTING; i++)
        onlineUpdate(NULL, false);
    return NULL;
}

const char *onlineConnect(uint32_t address, uint16_t port)
{
    onlineLeave();
    memset(&s_client, 0, sizeof s_client);
    if (!linkConnect(&s_client.link, address, port))
        return "There is no way to this address";
    clientStart(&s_client);
    s_playing = true;
    return NULL;
}

void onlineLeave(void)
{
    if (s_playing)
        clientClose(&s_client);
    s_playing = false;
    serverClose(s_server);
    s_server = NULL;
}

Client *onlineClient(void)
{
    return s_playing ? &s_client : NULL;
}

bool onlineHosting(void)
{
    return s_server != NULL;
}

unsigned onlineUpdate(Table *table, bool hold)
{
    if (!s_playing)
        return 0;
    unsigned events = clientUpdate(&s_client, table, g_settings.playerName, hold);
    if (s_server)
        serverUpdate(s_server);
    return events;
}
