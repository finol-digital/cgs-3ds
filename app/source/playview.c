// SPDX-License-Identifier: MIT

#include "playview.h"

#include "settings.h"

#include <math.h>

#define TABLE_CARD_W 36 // cards fit this at the usual zoom
#define TABLE_CARD_H 50
#define HAND_MARGIN 5
#define TAB_BUTTON_W 46
#define ROLL_FRAMES 24

Play g_play;

static float clamp(float value, float low, float high)
{
    return fmaxf(low, fminf(high, value));
}

// --- The table ---

float playTableBottom(void)
{
    return g_play.handHidden ? SCREEN_H - TABS_H : SCREEN_H - HAND_H - TABS_H;
}

static float middleY(void)
{
    return (BAR_H + playTableBottom()) / 2;
}

void playToScreen(float x, float y, float *screenX, float *screenY)
{
    float sine = sinf(C3D_AngleFromDegrees(g_play.angle)), cosine = cosf(C3D_AngleFromDegrees(g_play.angle));
    float dx = (x - g_play.viewX) * g_play.scale, dy = (y - g_play.viewY) * g_play.scale;
    *screenX = BOTTOM_W / 2 + dx * cosine - dy * sine;
    *screenY = middleY() + dx * sine + dy * cosine;
}

void playToTable(float screenX, float screenY, float *x, float *y)
{
    float sine = sinf(C3D_AngleFromDegrees(g_play.angle)), cosine = cosf(C3D_AngleFromDegrees(g_play.angle));
    float dx = (screenX - BOTTOM_W / 2) / g_play.scale, dy = (screenY - middleY()) / g_play.scale;
    *x = g_play.viewX + dx * cosine + dy * sine;
    *y = g_play.viewY - dx * sine + dy * cosine;
}

void playStackOnScreen(const TableStack *stack, float *x, float *y)
{
    float tableX = stack->x, tableY = stack->y;
    playGliding(stack->id, &tableX, &tableY);
    playToScreen(tableX, tableY, x, y);
}

void playItemOnScreen(const TableItem *item, float *x, float *y)
{
    float tableX = item->x, tableY = item->y;
    playGliding(item->id, &tableX, &tableY);
    playToScreen(tableX, tableY, x, y);
}

// Half of the size of the box around what is visible, in inches.
static void viewReach(float *x, float *y)
{
    float sine = fabsf(sinf(C3D_AngleFromDegrees(g_play.angle)));
    float cosine = fabsf(cosf(C3D_AngleFromDegrees(g_play.angle)));
    float width = BOTTOM_W / 2 / g_play.scale, height = (playTableBottom() - BAR_H) / 2 / g_play.scale;
    *x = width * cosine + height * sine;
    *y = width * sine + height * cosine;
}

void playMoveView(float x, float y)
{
    // Up to the edge of the mat, plus a little so that cards on the edge are fully visible.
    const TableLayout *layout = &g_play.table.layout;
    float margin = fmaxf(layout->cardWidth, layout->cardHeight) / 2 + 0.2f, reachX, reachY;
    viewReach(&reachX, &reachY);
    float limitX = fmaxf(0, layout->matWidth / 2 + margin - reachX);
    float limitY = fmaxf(0, layout->matHeight / 2 + margin - reachY);
    g_play.viewX = clamp(x, -limitX, limitX);
    g_play.viewY = clamp(y, -limitY, limitY);
}

void playSetZoom(float zoom, float angle)
{
    const Game *game = g_play.game;
    g_play.zoom = clamp(zoom, 0.5f, 3); // as in CGS
    g_play.angle = angle > 180 ? angle - 360 : angle <= -180 ? angle + 360 : angle;
    g_play.scale = fminf(TABLE_CARD_W / game->cardWidth, TABLE_CARD_H / game->cardHeight) * g_play.zoom;
    playMoveView(g_play.viewX, g_play.viewY);
}

void playResetView(void)
{
    const Game *game = g_play.game;
    float x = 0, y = 0;
    playSetZoom(1, g_play.seat > 0 && game->seatCount > 0 ? game->seatRotations[(g_play.seat - 1) % game->seatCount] : 0);
    playMoveView(0, 0);
    // With a deck for each player, start nearer to the own side. A shared one is rather in the middle.
    if (g_play.seat > 0 && game->sharing != DECK_SHARED)
        playToTable(BOTTOM_W / 2, middleY() + (playTableBottom() - middleY()) * 0.7f, &x, &y);
    playMoveView(x, y);
}

// Moves the view so that what reaches that many pixels from the point is visible, if it fits.
static void showAround(float x, float y, float reachX, float reachY)
{
    float screenX, screenY;
    float top = BAR_H + (playViewed() >= 0 ? VIEWER_H : 0), bottom = playTableBottom();
    playToScreen(x, y, &screenX, &screenY);
    float insideX = clamp(screenX, fminf(reachX, BOTTOM_W / 2), fmaxf(BOTTOM_W - reachX, BOTTOM_W / 2));
    float insideY = clamp(screenY, fminf(top + reachY, (top + bottom) / 2), fmaxf(bottom - reachY, (top + bottom) / 2));
    if (insideX == screenX && insideY == screenY)
        return;
    float toX, toY;
    playToTable(BOTTOM_W / 2 + screenX - insideX, middleY() + screenY - insideY, &toX, &toY);
    playMoveView(toX, toY);
}

void playShow(float x, float y)
{
    float card = fmaxf(g_play.table.layout.cardWidth, g_play.table.layout.cardHeight) * g_play.scale / 2;
    showAround(x, y, card, card);
}

void playShowSelected(void)
{
    const Table *table = &g_play.table;
    int stack = playSelectedStack(), item = playSelectedItem();
    if (item >= 0) {
        showAround(table->items[item].x, table->items[item].y, playItemSize() / 2, playItemSize() / 2);
    } else if (stack >= 0) {
        float angle = C3D_AngleFromDegrees(table->stacks[stack].rotation + g_play.angle);
        float sine = fabsf(sinf(angle)), cosine = fabsf(cosf(angle));
        float width = table->layout.cardWidth * g_play.scale / 2, height = table->layout.cardHeight * g_play.scale / 2;
        showAround(table->stacks[stack].x, table->stacks[stack].y, width * cosine + height * sine,
                   width * sine + height * cosine);
    }
}

SetupArea playVisible(void)
{
    float x, y;
    viewReach(&x, &y);
    return (SetupArea){g_play.viewX - x, g_play.viewY - y, g_play.viewX + x, g_play.viewY + y, g_play.seat,
                       g_play.table.layout.facing};
}

Area playAreaAt(int x, int y)
{
    (void)x;
    if (y < BAR_H)
        return AREA_BAR;
    if (playViewed() >= 0 && y < BAR_H + VIEWER_H)
        return AREA_VIEWER;
    if (y < playTableBottom())
        return AREA_TABLE;
    return y < playTableBottom() + TABS_H ? AREA_TABS : AREA_HAND;
}

// --- The hand ---

static const TableHand *hand(void)
{
    return &g_play.table.hands[g_play.table.currentHand];
}

static float handStep(void)
{
    float room = BOTTOM_W - 2 * HAND_MARGIN - g_play.handW;
    return hand()->count > 1 ? fminf(g_play.handW + 4, room / (hand()->count - 1)) : 0;
}

float playHandX(int index)
{
    float width = handStep() * (hand()->count - 1) + g_play.handW;
    return (BOTTOM_W - width) / 2 + index * handStep();
}

int playHandAt(float x)
{
    for (int i = hand()->count - 1; i >= 0; i--)
        if (x >= playHandX(i) && x < playHandX(i) + g_play.handW)
            return i;
    return -1;
}

int playHandGap(float x)
{
    int index = 0;
    float half = fminf(g_play.handW, handStep() > 0 ? handStep() : g_play.handW) / 2;
    while (index < hand()->count && x > playHandX(index) + half)
        index++;
    return index;
}

float playTabX(int tab, float *width)
{
    const Table *table = &g_play.table;
    // A single hand has a longer name.
    float hands = table->handCount == 1 ? 76 : 42;
    *width = 0;
    if (tab < table->handCount) {
        *width = hands;
        return tab * hands;
    }
    if (tab == TAB_ADD && table->handCount < TABLE_MAX_HANDS) {
        *width = 24;
        return table->handCount * hands;
    }
    if (tab == TAB_DECK) {
        float left = table->handCount * hands + (table->handCount < TABLE_MAX_HANDS ? 24 : 0);
        *width = BOTTOM_W - 2 * TAB_BUTTON_W - left;
        return left;
    }
    if (tab == TAB_DRAW || tab == TAB_DEAL) {
        *width = TAB_BUTTON_W;
        return BOTTOM_W - (tab == TAB_DRAW ? 1 : 2) * TAB_BUTTON_W;
    }
    return 0;
}

int playTabAt(float x)
{
    for (int tab = 0; tab < TAB_NONE; tab++) {
        float width, left = playTabX(tab, &width);
        if (x >= left && x < left + width)
            return tab;
    }
    return TAB_NONE;
}

// --- The cards of a stack ---

int playViewed(void)
{
    return g_play.viewing ? tableFind(&g_play.table, g_play.viewing) : -1;
}

float playViewerStep(void)
{
    static const float overlap[] = {1.04f, 0.5f, 0.2f}; // as in CGS
    return g_play.handW * overlap[g_settings.overlap];
}

float playViewerX(int index)
{
    return HAND_MARGIN + index * playViewerStep() - g_play.viewerScroll;
}

float playViewerWidth(void)
{
    int stack = playViewed(), count = stack < 0 ? 0 : g_play.table.stacks[stack].count;
    return fmaxf(0, (count - 1) * playViewerStep() + g_play.handW + 2 * HAND_MARGIN - BOTTOM_W);
}

int playViewerAt(float x)
{
    int stack = playViewed();
    for (int i = stack < 0 ? -1 : g_play.table.stacks[stack].count - 1; i >= 0; i--)
        if (x >= playViewerX(i) && x < playViewerX(i) + g_play.handW)
            return i;
    return -1;
}

int playViewerGap(float x)
{
    int stack = playViewed(), count = stack < 0 ? 0 : g_play.table.stacks[stack].count, index = 0;
    while (index < count && x > playViewerX(index) + playViewerStep() / 2)
        index++;
    return index;
}

// --- Dice and counters ---

float playItemSize(void)
{
    static const float sizes[] = {30, 38, 48};
    return sizes[g_settings.pieceSize] * clamp(g_play.zoom, 0.7f, 1.5f);
}

int playItemAt(float x, float y)
{
    for (int i = g_play.table.itemCount - 1; i >= 0; i--) {
        float itemX, itemY;
        playToScreen(g_play.table.items[i].x, g_play.table.items[i].y, &itemX, &itemY);
        if (fabsf(itemX - x) <= playItemSize() / 2 && fabsf(itemY - y) <= playItemSize() / 2)
            return i;
    }
    return -1;
}

void playRoll(u32 id)
{
    if (g_play.rollFrames == 0)
        g_play.rollCount = 0;
    g_play.rollFrames = ROLL_FRAMES;
    if (!playIsRolling(id) && g_play.rollCount < TABLE_MAX_ITEMS)
        g_play.rolling[g_play.rollCount++] = id;
}

bool playIsRolling(u32 id)
{
    for (int i = 0; g_play.rollFrames > 0 && i < g_play.rollCount; i++)
        if (g_play.rolling[i] == id)
            return true;
    return false;
}

// --- Selection ---

int playSelectedStack(void)
{
    return g_play.selected.place == STACK ? tableFind(&g_play.table, g_play.selected.index) : -1;
}

int playSelectedItem(void)
{
    return g_play.selected.place == ITEM ? tableFindItem(&g_play.table, g_play.selected.index) : -1;
}

bool playIsThere(Selection selection)
{
    const Table *table = &g_play.table;
    switch (selection.place) {
    case STACK: return tableFind(table, selection.index) >= 0;
    case ITEM: return tableFindItem(table, selection.index) >= 0;
    case HAND: return (int)selection.index < hand()->count;
    case VIEWED: return playViewed() >= 0 && (int)selection.index < table->stacks[playViewed()].count;
    default: return true;
    }
}

bool playSelectedCard(TablePlace *place)
{
    *place = (TablePlace){.kind = ON_STACK};
    switch (g_play.selected.place) {
    case STACK: place->index = playSelectedStack(); break;
    case VIEWED:
        place->index = playViewed();
        place->position = g_play.selected.index;
        break;
    case HAND:
        place->kind = IN_HAND;
        place->index = g_play.table.currentHand;
        place->position = g_play.selected.index;
        break;
    default: return false;
    }
    return place->index >= 0;
}

bool playSelectedMany(void)
{
    int stack = playSelectedStack();
    return stack >= 0 && g_play.table.stacks[stack].count > 1;
}

void playSelectStack(int stack)
{
    g_play.selected = stack >= 0 ? (Selection){STACK, g_play.table.stacks[stack].id} : (Selection){NOTHING, 0};
}

void playSelectHand(int index)
{
    if (index >= hand()->count)
        index = hand()->count - 1;
    g_play.selected = index >= 0 ? (Selection){HAND, index} : (Selection){NOTHING, 0};
}

static void centerOf(Selection selection, float *x, float *y)
{
    const Table *table = &g_play.table;
    if (selection.place == HAND) {
        *x = playHandX(selection.index) + g_play.handW / 2;
        *y = SCREEN_H - HAND_H / 2;
    } else if (selection.place == VIEWED) {
        *x = playViewerX(selection.index) + g_play.handW / 2;
        *y = BAR_H + VIEWER_H / 2;
    } else if (selection.place == ITEM) {
        const TableItem *item = &table->items[tableFindItem(table, selection.index)];
        playToScreen(item->x, item->y, x, y);
        *y = clamp(*y, -10000, playTableBottom() - 1);
    } else {
        const TableStack *stack = &table->stacks[tableFind(table, selection.index)];
        playToScreen(stack->x, stack->y, x, y);
        *y = clamp(*y, -10000, playTableBottom() - 1);
    }
}

// Whether the selection can move from one to the other, to the side or up and down.
static bool leadsTo(Selection from, Selection to, bool sideways)
{
    bool fromTable = from.place == STACK || from.place == ITEM, toTable = to.place == STACK || to.place == ITEM;
    if (sideways) // stays in the hand, or among the cards of the stack
        return from.place == to.place || (fromTable && toTable);
    return !(from.place == to.place && !fromTable) || (fromTable && toTable);
}

void playSelectNext(int dx, int dy)
{
    const Table *table = &g_play.table;
    int stacks = table->stackCount, items = table->itemCount, held = g_play.handHidden ? 0 : hand()->count;
    int viewed = playViewed() < 0 ? 0 : table->stacks[playViewed()].count;
    if (g_play.selected.place == NOTHING) {
        if (viewed > 0)
            g_play.selected = (Selection){VIEWED, 0};
        else if (held > 0)
            playSelectHand(0);
        else if (stacks > 0)
            playSelectStack(stacks - 1);
    } else {
        float fromX, fromY, best = INFINITY;
        Selection next = g_play.selected;
        centerOf(g_play.selected, &fromX, &fromY);
        for (int i = 0; i < stacks + items + held + viewed; i++) {
            Selection other = i < stacks                  ? (Selection){STACK, table->stacks[i].id}
                              : i < stacks + items        ? (Selection){ITEM, table->items[i - stacks].id}
                              : i < stacks + items + held ? (Selection){HAND, i - stacks - items}
                                                          : (Selection){VIEWED, i - stacks - items - held};
            if (!leadsTo(g_play.selected, other, dx != 0))
                continue;
            float x, y;
            centerOf(other, &x, &y);
            // The nearest one, but rather straight ahead
            float ahead = (x - fromX) * dx + (y - fromY) * dy;
            float aside = fabsf((x - fromX) * dy) + fabsf((y - fromY) * dx);
            if (ahead > 0.5f && ahead + 2 * aside < best) {
                best = ahead + 2 * aside;
                next = other;
            }
        }
        g_play.selected = next;
    }

    Selection now = g_play.selected;
    if (now.place == ITEM) {
        const TableItem *item = &table->items[playSelectedItem()];
        playShow(item->x, item->y);
    } else if (now.place == STACK) {
        const TableStack *stack = &table->stacks[playSelectedStack()];
        playShow(stack->x, stack->y);
    } else if (now.place == VIEWED) {
        float left = playViewerX(now.index);
        g_play.viewerScroll += fminf(0, left - HAND_MARGIN) + fmaxf(0, left + g_play.handW + HAND_MARGIN - BOTTOM_W);
    }
}

float playActionX(int index, int count, float *width)
{
    // The last one opens the menu and is always at the left.
    const float menu = 44, all = BOTTOM_W - menu;
    *width = all / count;
    return menu + index * *width;
}
