// SPDX-License-Identifier: MIT

#include "playview.h"

#include "online.h"
#include "settings.h"

#include <math.h>
#include <string.h>

#define MAX_GLIDES 32
#define GLIDE 0.75f // what is left of the way after each frame

#define table (&g_play.table)
#define NOTICE(...) snprintf(g_play.notice, sizeof g_play.notice, __VA_ARGS__)

static struct {
    // Things that others have moved are drawn on their way from where they were.
    struct {
        u32 id;
        float x, y; // to where it was, in inches
    } glides[MAX_GLIDES];
    int glideCount;
    CtpPlayer players[CTP_PLAYERS]; // that were told about
    int playerCount;
} s;

// --- Changes by others ---

static int findGlide(u32 id)
{
    for (int i = 0; i < s.glideCount; i++)
        if (s.glides[i].id == id)
            return i;
    return -1;
}

static void glide(u32 id, float fromX, float fromY, float toX, float toY)
{
    int i = findGlide(id);
    if (i < 0) {
        if (s.glideCount == MAX_GLIDES || (fromX == toX && fromY == toY))
            return;
        i = s.glideCount++;
        s.glides[i].id = id;
        s.glides[i].x = s.glides[i].y = 0;
    }
    s.glides[i].x += fromX - toX;
    s.glides[i].y += fromY - toY;
}

static void onChange(const Table *before, const CtpChange *change)
{
    if (change->kind == CHANGE_ITEM) {
        int index = tableFindItem(before, change->id);
        const TableItem *item = index < 0 ? NULL : &before->items[index];
        if (change->item.sides > 0 && change->item.rolls != (item ? item->rolls : 0))
            playRoll(change->id);
        if (item)
            glide(change->id, item->x, item->y, change->item.x, change->item.y);
    } else if (change->kind == CHANGE_STACK) {
        int index = tableFind(before, change->id);
        if (index < 0)
            return;
        const TableStack *stack = &before->stacks[index];
        const char *name = tableName(before, index);
        if ((change->parts & PART_LOOK) && change->stack.shuffles != stack->shuffles)
            NOTICE("%s was shuffled", *name ? name : "A stack");
        bool inZone = change->parts & PART_LOOK ? change->stack.zone >= 0 : stack->zone >= 0;
        if ((change->parts & PART_PLACE) && !inZone)
            glide(change->id, stack->x, stack->y, change->stack.x, change->stack.y);
    }
}

void playOnlineStart(void)
{
    memset(&s, 0, sizeof s);
    g_play.client = onlineClient();
    g_play.seat = g_play.client ? g_play.client->seat : 0;
    if (g_play.client)
        g_play.client->onChange = onChange;
}

void playOnlineFrame(void)
{
    for (int i = s.glideCount - 1; i >= 0; i--) {
        s.glides[i].x *= GLIDE;
        s.glides[i].y *= GLIDE;
        if (hypotf(s.glides[i].x, s.glides[i].y) * g_play.scale < 0.5f)
            s.glides[i] = s.glides[--s.glideCount];
    }
}

void playGliding(u32 id, float *x, float *y)
{
    int i = findGlide(id);
    if (i >= 0) {
        *x += s.glides[i].x;
        *y += s.glides[i].y;
    }
}

// --- Players ---

static const CtpPlayer *find(const CtpPlayer *players, int count, int seat)
{
    for (int i = 0; i < count; i++)
        if (players[i].seat == seat)
            return &players[i];
    return NULL;
}

void playTellPlayers(void)
{
    const Client *client = g_play.client;
    for (int i = 0; i < client->playerCount && s.playerCount > 0; i++)
        if (!find(s.players, s.playerCount, client->players[i].seat))
            NOTICE("%s has joined", client->players[i].name);
    for (int i = 0; i < s.playerCount; i++)
        if (!find(client->players, client->playerCount, s.players[i].seat))
            NOTICE("%s has left", s.players[i].name);
    memcpy(s.players, client->players, sizeof s.players);
    s.playerCount = client->playerCount;
}

const char *playHolder(int seat)
{
    if (seat == 0 || seat == g_play.seat || !g_play.client)
        return NULL;
    const CtpPlayer *player = clientPlayer(g_play.client, seat);
    return player ? player->name : "Somebody";
}

// --- Drawing ---

static void drawHolder(const char *name, float x, float y)
{
    float size = 0.38f, width = fminf(90, textWidth(name, size));
    if (y < BAR_H - 6 || y > playTableBottom() + 6)
        return;
    x = fmaxf(width / 2 + 4, fminf(x, BOTTOM_W - width / 2 - 4));
    C2D_DrawRectSolid(x - width / 2 - 3, y - 7, 0.5f, width + 6, 14, CLR_SELECTED);
    drawTextFit(name, x - width / 2, y, size, COLOR(0, 0, 0), 90);
}

void playDrawHolders(void)
{
    const char *name;
    float x, y;
    if (!g_play.client)
        return;
    for (int i = 0; i < table->stackCount; i++)
        if ((name = playHolder(table->stacks[i].holder))) {
            playStackOnScreen(&table->stacks[i], &x, &y);
            drawHolder(name, x, y);
        }
    for (int i = 0; i < table->itemCount; i++)
        if ((name = playHolder(table->items[i].holder))) {
            playItemOnScreen(&table->items[i], &x, &y);
            drawHolder(name, x, y - playItemSize() / 2 - 8);
        }
}

void playDrawPlayers(float y)
{
    const Client *client = g_play.client;
    char text[96];
    for (int i = 0; i < client->playerCount; i++, y += 15) {
        const CtpPlayer *player = &client->players[i];
        bool own = player->seat == g_play.seat;
        // One's own values are known sooner.
        int points = own ? table->points : player->points;
        int cards = own ? table->hands[table->currentHand].count : player->hand;
        u32 color = own ? CLR_SELECTED : CLR_TEXT;
        snprintf(text, sizeof text, "%d. %s%s", player->seat, own ? g_settings.playerName : player->name,
                 player->seat == 1 ? " (host)" : "");
        drawTextFit(text, 20, y + 7, 0.48f, color, 190);
        snprintf(text, sizeof text, "%d point%s", points, points == 1 ? "" : "s");
        drawTextRight(text, 302, y + 7, 0.48f, color);
        snprintf(text, sizeof text, "%d card%s", cards, cards == 1 ? "" : "s");
        drawTextRight(text, TOP_W - 20, y + 7, 0.48f, color);
    }
    if (onlineHosting())
        snprintf(text, sizeof text, "Others can join at %s", networkAddress());
    else
        snprintf(text, sizeof text, "START: menu, help");
    drawText(text, 20, 218, 0.48f, CLR_DIM, 0);
}
