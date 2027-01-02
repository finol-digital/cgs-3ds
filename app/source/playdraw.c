// SPDX-License-Identifier: MIT

#include "playview.h"

#include "settings.h"

#include <math.h>
#include <string.h>

#define ZONE_FILL C2D_Color32(0xFF, 0xFF, 0xFF, 0x28)
#define ZONE_EDGE C2D_Color32(0xFF, 0xFF, 0xFF, 0x90)
#define ZONE_EDGE_DARK C2D_Color32(0x00, 0x00, 0x00, 0x90)
// The mat of CGS for games without one: a grid of half inches on the default mat of 36 inches
#define CLR_MAT COLOR(0x2D, 0x34, 0x3E)
#define CLR_MAT_BORDER COLOR(0xD6, 0x7D, 0x3E)
#define MAT_CELLS 73 // half a cell on each side is border
#define CLR_EDGE COLOR(0x20, 0x20, 0x20)
#define HAND_IMAGES 40 // leaves half of the loaded images for the table
#define PRELOAD_IMAGES 16

#define table (&g_play.table)

// --- Shapes ---

static u32 backOf(const TableCard *card)
{
    const Pack *pack = &g_play.game->pack;
    u32 back = pack->cards[card->card].back;
    return back == PACK_NONE ? g_play.game->cardBack : pack->backs[back].image;
}

static u32 frontOf(const TableCard *card)
{
    return g_play.game->pack.cards[card->card].image;
}

static void drawRotatedRect(float x, float y, float width, float height, float degrees, u32 color)
{
    C3D_Mtx view;
    C2D_ViewSave(&view);
    C2D_ViewTranslate(x, y);
    C2D_ViewRotateDegrees(degrees);
    C2D_DrawRectSolid(-width / 2, -height / 2, 0.5f, width, height, color);
    C2D_ViewRestore(&view);
}

static void drawOutline(float width, float height, u32 color)
{
    C2D_DrawRectSolid(-width / 2, -height / 2, 0.5f, width, 1, color);
    C2D_DrawRectSolid(-width / 2, height / 2 - 1, 0.5f, width, 1, color);
    C2D_DrawRectSolid(-width / 2, 1 - height / 2, 0.5f, 1, height - 2, color);
    C2D_DrawRectSolid(width / 2 - 1, 1 - height / 2, 0.5f, 1, height - 2, color);
}

// With a dark line inside the edge, so that one of them stands out on any play mat
static void drawFrame(float x, float y, float width, float height, float degrees, u32 fill, u32 edge)
{
    C3D_Mtx view;
    C2D_ViewSave(&view);
    C2D_ViewTranslate(x, y);
    C2D_ViewRotateDegrees(degrees);
    C2D_DrawRectSolid(-width / 2, -height / 2, 0.5f, width, height, fill);
    drawOutline(width, height, edge);
    if (width > 4 && height > 4)
        drawOutline(width - 2, height - 2, ZONE_EDGE_DARK);
    C2D_ViewRestore(&view);
}

// Its bottom right corner is at the given point.
static void drawBadge(int number, float right, float bottom)
{
    char text[8];
    snprintf(text, sizeof text, "%d", number);
    float width = 5 + 7 * strlen(text);
    C2D_DrawRectSolid(right - width, bottom - 14, 0.5f, width, 14, C2D_Color32(0, 0, 0, 0xC0));
    drawText(text, right - width + 3, bottom - 14, 0.45f, CLR_TEXT, 0);
}

// Dark, so that white text in the middle of it is legible on any play mat or card
static void drawLabelBack(float centerX, float centerY, float width)
{
    C2D_DrawRectSolid(roundf(centerX - width / 2) - 2, roundf(centerY) - 6, 0.5f, ceilf(width) + 4, 12, C2D_Color32(0, 0, 0, 0xA0));
}

// --- The table ---

static void drawDefaultMat(float x, float y, float width, float height)
{
    float cellW = width / MAT_CELLS, cellH = height / MAT_CELLS;
    // Lines are 1/25 of a cell. Those thinner than a pixel are fainter instead.
    float line = fminf(cellW, cellH) / 25, thick = fmaxf(1, line);
    u32 color = C2D_Color32(0x64, 0x00, 0x10, (u8)(0xFF * fminf(1, fmaxf(0.35f, line))));
    C3D_Mtx view;
    C2D_ViewSave(&view);
    C2D_ViewTranslate(x, y);
    C2D_ViewRotateDegrees(g_play.angle);
    C2D_DrawRectSolid(-width / 2, -height / 2, 0.5f, width, height, CLR_MAT_BORDER);
    float left = (cellW - width) / 2, top = (cellH - height) / 2;
    C2D_DrawRectSolid(left, top, 0.5f, width - cellW, height - cellH, CLR_MAT);
    for (int i = 1; i < MAT_CELLS - 1; i++) {
        C2D_DrawRectSolid(left + i * cellW - thick / 2, top, 0.5f, thick, height - cellH, color);
        C2D_DrawRectSolid(left, top + i * cellH - thick / 2, 0.5f, width - cellW, thick, color);
    }
    C2D_ViewRestore(&view);
}

static void drawMat(void)
{
    const Game *game = g_play.game;
    const TableLayout *layout = &table->layout;
    float x, y;
    playToScreen(0, 0, &x, &y);
    float width = layout->matWidth * g_play.scale, height = layout->matHeight * g_play.scale;
    if (game->playMat == PACK_NONE)
        drawDefaultMat(x, y, width, height);
    else if (!drawImageRotated(game->playMat, IMAGE_ZOOM, x, y, width, height, g_play.angle) &&
             !drawImageRotated(game->playMat, IMAGE_THUMB, x, y, width, height, g_play.angle))
        drawRotatedRect(x, y, width, height, g_play.angle, CLR_MAT);

    // There is room for few large images, and the top screen needs one as well.
    bool large = true;
    for (int i = 0; i < game->boardCount; i++) {
        const GameBoard *board = &game->boards[i];
        if (!(table->boards >> i & 1))
            continue;
        playToScreen(board->x, board->y, &x, &y);
        width = board->width * g_play.scale;
        height = board->height * g_play.scale;
        if (!(large && drawImageRotated(board->image, IMAGE_ZOOM, x, y, width, height, g_play.angle)) &&
            !drawImageRotated(board->image, IMAGE_THUMB, x, y, width, height, g_play.angle))
            drawRotatedRect(x, y, width, height, g_play.angle, CLR_BLANK);
        large = false;
    }
}

static void drawZones(int target)
{
    for (int i = 0; i < g_play.game->zoneCount; i++) {
        const GameZone *zone = &g_play.game->zones[i];
        float x, y, width = zone->width * g_play.scale, height = zone->height * g_play.scale;
        playToScreen(zone->x, zone->y, &x, &y);
        drawFrame(x, y, width, height, zone->rotation + g_play.angle, ZONE_FILL, i == target ? CLR_ACCENT : ZONE_EDGE);
        char text[GAME_TEXT + 16];
        int count = 0, sum = zone->kind == ZONE_DICE ? tableSum(table, i, &count) : 0;
        snprintf(text, sizeof text, "%s", zone->title[0] ? zone->title : zone->kind == ZONE_DICE ? "Dice" : "");
        if (count > 0)
            snprintf(text + strlen(text), sizeof text - strlen(text), ": %d", sum);
        if (!text[0])
            continue;
        // At its top edge as seen on the screen, unless that is out of view.
        float turned = C3D_AngleFromDegrees(zone->rotation + g_play.angle);
        float reach = (fabsf(cosf(turned)) * height + fabsf(sinf(turned)) * width) / 2;
        float room = fmaxf(30, fabsf(cosf(turned)) * width + fabsf(sinf(turned)) * height - 6);
        float size = fmaxf(0.34f, fminf(0.42f, room / textWidth(text, 1)));
        y = fmaxf(y - reach + 7, fminf(y, BAR_H + 8));
        drawLabelBack(x, y, textWidth(text, size));
        drawTextCentered(text, x, y, size, CLR_TEXT);
    }
}

// A target is where the dragged cards would be dropped.
static void drawStack(int index, bool selected, bool target)
{
    const TableStack *stack = &table->stacks[index];
    const TableCard *top = &table->cards[stack->top];
    float width = roundf(table->layout.cardWidth * g_play.scale), height = roundf(table->layout.cardHeight * g_play.scale);
    float x, y, rotation = stack->rotation + g_play.angle, reach = (width + height) / 2 + 8;
    playStackOnScreen(stack, &x, &y);
    // Whole pixels, so that cards look sharp and do not shimmer.
    x = floorf(x - width / 2) + width / 2;
    y = floorf(y - height / 2) + height / 2;
    if (x < -reach || x > BOTTOM_W + reach || y < BAR_H - reach || y > SCREEN_H + reach)
        return;

    // The edges of up to two cards underneath.
    for (int i = stack->count > 3 ? 2 : stack->count > 1 ? 1 : 0; i > 0; i--)
        drawRotatedRect(x + i * 2, y + i * 2, width, height, rotation,
                        i == 1 ? COLOR(0xD0, 0xD0, 0xD0) : COLOR(0x90, 0x90, 0x90));
    drawRotatedRect(x, y, width + (selected || target ? 6 : 2), height + (selected || target ? 6 : 2), rotation,
                    target ? CLR_ACCENT : selected ? CLR_SELECTED : CLR_EDGE);
    if (!drawImageRotated(top->faceUp ? frontOf(top) : backOf(top), IMAGE_THUMB, x, y, width, height, rotation))
        drawRotatedRect(x, y, width, height, rotation, CLR_BLANK);
    if (stack->count > 1)
        drawBadge(stack->count, x + width / 2, y + height / 2);

    // Have the other side ready for when the card is flipped or drawn, but leave room for others.
    C2D_Image ignored;
    if (!top->faceUp && (selected || index < PRELOAD_IMAGES))
        imageGet(frontOf(top), IMAGE_THUMB, &ignored);
}

// Names at the top of the stacks, after all cards so that none covers them
static void drawNames(void)
{
    float height = table->layout.cardHeight * g_play.scale / 2, room = table->layout.cardWidth * g_play.scale + 24;
    for (int i = 0; i < table->stackCount; i++) {
        const TableStack *stack = &table->stacks[i];
        const char *name = tableName(table, i);
        if (!*name || stack->count < 2 || (g_play.dragging && i == table->stackCount - 1))
            continue;
        float x, y, size = fmaxf(0.32f, fminf(0.38f, room / textWidth(name, 1)));
        playStackOnScreen(stack, &x, &y);
        float width = fminf(room, textWidth(name, size));
        y -= fmaxf(0, height - 8);
        if (y < BAR_H - height || y > playTableBottom() + height || x < -room || x > BOTTOM_W + room)
            continue;
        x = fmaxf(width / 2 + 2, fminf(x, BOTTOM_W - width / 2 - 2));
        drawLabelBack(x, y, width);
        drawTextFit(name, x - width / 2, y, size, CLR_TEXT, room);
    }
}

// A die or counter around the middle of the view
static void drawItemHere(const TableItem *item, bool selected)
{
    const u32 colors[TABLE_COLORS] = {COLOR(0xFA, 0xFA, 0xFA), COLOR(0xC6, 0x28, 0x28), COLOR(0x2E, 0x7D, 0x32),
                                             COLOR(0x15, 0x65, 0xC0), COLOR(0x75, 0x75, 0x75)};
    float size = playItemSize(), half = roundf(size / 2);
    int value = item->value;
    if (item->sides && playIsRolling(item->id))
        value = 1 + (g_play.rollFrames / 4 * 7 + item->value) % item->sides;
    u32 border = selected ? CLR_SELECTED : CLR_EDGE, color = colors[item->color];
    u32 ink = item->color == TABLE_WHITE ? COLOR(0, 0, 0) : CLR_TEXT;
    if (item->sides) {
        C2D_DrawRectSolid(-half, -half, 0.5f, 2 * half, 2 * half, border);
        C2D_DrawRectSolid(2 - half, 2 - half, 0.5f, 2 * half - 4, 2 * half - 4, color);
    } else {
        C2D_DrawCircleSolid(0, 0, 0.5f, half + 1, border);
        C2D_DrawCircleSolid(0, 0, 0.5f, half - 1, color);
    }

    if (item->sides == 6) {
        // Bits of a 3x3 grid of pips, from the top left.
        static const u16 pips[] = {0x010, 0x101, 0x111, 0x145, 0x155, 0x16D};
        for (int i = 0; i < 9; i++)
            if (pips[value - 1] >> i & 1)
                C2D_DrawCircleSolid((i % 3 - 1) * size * 0.23f, (i / 3 - 1) * size * 0.23f, 0.5f, size * 0.09f, ink);
        return;
    }
    if (!item->sides && value == 0) {
        // Just a marker
        C2D_DrawCircleSolid(0, 0, 0.5f, half * 0.55f, ink);
        C2D_DrawCircleSolid(0, 0, 0.5f, half * 0.35f, color);
        return;
    }
    char text[8];
    snprintf(text, sizeof text, "%d", value);
    float letters = (strlen(text) > 3 ? 0.4f : 0.55f) * size / 30;
    drawTextCentered(text, 0, item->sides ? -4 * size / 30 : 0, letters, ink);
    if (item->sides) {
        snprintf(text, sizeof text, "d%d", item->sides);
        drawTextCentered(text, 0, 8 * size / 30, 0.35f * size / 30, ink);
    }
}

static void drawItem(int index)
{
    const TableItem *item = &table->items[index];
    float x, y;
    C3D_Mtx view;
    playItemOnScreen(item, &x, &y);
    C2D_ViewSave(&view);
    C2D_ViewTranslate(floorf(x), floorf(y));
    C2D_ViewRotateDegrees(item->rotation);
    drawItemHere(item, playSelectedItem() == index);
    C2D_ViewRestore(&view);
}

// --- Rows of cards ---

static void drawRowCard(const TableCard *card, float x, float y, bool selected, bool load)
{
    float border = selected ? 2 : 1, width = g_play.handW, height = g_play.handH;
    x = floorf(x);
    C2D_DrawRectSolid(x - border, y - border, 0.5f, width + 2 * border, height + 2 * border,
                      selected ? CLR_SELECTED : CLR_EDGE);
    if (!load || !drawImage(frontOf(card), IMAGE_THUMB, x, y, width, height))
        C2D_DrawRectSolid(x, y, 0.5f, width, height, CLR_BLANK);
}

static bool isMoving(void)
{
    return g_play.dragging && g_play.selected.place == STACK;
}

static void drawHand(void)
{
    const TableHand *hand = &table->hands[table->currentHand];
    float top = SCREEN_H - HAND_H, y = top + floorf((HAND_H - g_play.handH) / 2) + 1;
    C2D_DrawRectSolid(0, top, 0.5f, BOTTOM_W, HAND_H, CLR_BAR);
    if (hand->count == 0 && !isMoving())
        drawTextCentered("Drag cards here to hold them", BOTTOM_W / 2, top + HAND_H / 2, 0.5f, CLR_DIM);
    // More images than can be loaded would keep replacing each other, so show those near the selected card.
    int middle = g_play.selected.place == HAND ? (int)g_play.selected.index : hand->count / 2;
    int first = fmaxf(0, fminf(middle - HAND_IMAGES / 2, hand->count - HAND_IMAGES));
    for (int i = 0; i < hand->count; i++) {
        bool selected = g_play.selected.place == HAND && (int)g_play.selected.index == i;
        drawRowCard(&table->cards[hand->cards[i]], playHandX(i), y - (selected ? 2 : 0), selected,
                    i >= first && i < first + HAND_IMAGES);
    }
    if (isMoving() && playAreaAt(g_play.touchX, g_play.touchY) == AREA_HAND) {
        // Where the card will go.
        int gap = playHandGap(g_play.touchX);
        float x = hand->count == 0 ? BOTTOM_W / 2 : gap < hand->count ? playHandX(gap) - 2 : playHandX(gap - 1) + g_play.handW + 2;
        C2D_DrawRectSolid(x - 1, top + 2, 0.5f, 3, HAND_H - 4, CLR_ACCENT);
    }
}

static void drawViewer(void)
{
    int stack = playViewed();
    if (stack < 0)
        return;
    const TableStack *viewed = &table->stacks[stack];
    float y = BAR_H + 14;
    C2D_DrawRectSolid(0, BAR_H, 0.5f, BOTTOM_W, VIEWER_H, CLR_PANEL);
    C2D_DrawRectSolid(0, BAR_H + VIEWER_H - 1, 0.5f, BOTTOM_W, 1, CLR_GOLD_DARK);
    char text[TABLE_NAME + 48];
    const char *name = tableName(table, stack);
    snprintf(text, sizeof text, "%s: %d card%s, from the top", *name ? name : "Stack", viewed->count, viewed->count == 1 ? "" : "s");
    drawTextFit(text, 6, BAR_H + 7, 0.4f, CLR_GOLD, BOTTOM_W - 12);
    int index = 0;
    g_play.viewerScroll = fmaxf(0, fminf(g_play.viewerScroll, playViewerWidth()));
    for (int card = viewed->top; card >= 0; card = table->cards[card].below, index++) {
        float x = playViewerX(index);
        if (x > -g_play.handW && x < BOTTOM_W)
            drawRowCard(&table->cards[card], x, y,
                        g_play.selected.place == VIEWED && (int)g_play.selected.index == index, true);
    }
    float hidden = playViewerWidth();
    if (hidden > 0) {
        float bar = BOTTOM_W * BOTTOM_W / (hidden + BOTTOM_W);
        C2D_DrawRectSolid((BOTTOM_W - bar) * g_play.viewerScroll / hidden, BAR_H + VIEWER_H - 4, 0.5f, bar, 3, CLR_GOLD_DARK);
    }
    if (isMoving() && playAreaAt(g_play.touchX, g_play.touchY) == AREA_VIEWER)
        C2D_DrawRectSolid(playViewerX(playViewerGap(g_play.touchX)) - 2, BAR_H + 12, 0.5f, 3, VIEWER_H - 16, CLR_ACCENT);
}

// --- Bars ---

// The name of the deck to deal from and how many cards it has, with an arrow as it opens a list
static void drawDeckTab(float top, bool over)
{
    float width, x = playTabX(TAB_DECK, &width), middle = top + TABS_H / 2;
    int deck = tableDeck(table);
    u32 color = over ? COLOR(0, 0, 0) : CLR_GOLD;
    char count[8] = "";
    C2D_DrawRectSolid(x + 3, top + 1, 0.5f, width - 6, TABS_H - 2, over ? CLR_ACCENT : CLR_GOLD_DARK);
    if (!over)
        C2D_DrawRectSolid(x + 4, top + 2, 0.5f, width - 8, TABS_H - 4, CLR_PANEL);
    float right = x + width - 9;
    C2D_DrawTriangle(right - 8, middle - 2, color, right, middle - 2, color, right - 4, middle + 3, color, 0.5f);
    right -= 13;
    if (deck >= 0) {
        snprintf(count, sizeof count, "%d", table->stacks[deck].count);
        right -= textWidth(count, 0.42f);
        drawTextFit(count, right, middle, 0.42f, over ? color : CLR_TEXT, width);
        right -= 5;
    }
    const char *name = deck < 0 ? "No deck" : tableName(table, deck);
    drawTextFit(*name ? name : "Stack", x + 8, middle, 0.42f, color, right - x - 8);
}

static void drawTabs(void)
{
    float top = playTableBottom(), width, middle = top + TABS_H / 2;
    C2D_DrawRectSolid(0, top, 0.5f, BOTTOM_W, TABS_H, CLR_PANEL);
    int over = isMoving() && playAreaAt(g_play.touchX, g_play.touchY) == AREA_TABS ? playTabAt(g_play.touchX) : TAB_NONE;
    for (int tab = 0; tab < table->handCount; tab++) {
        char text[24];
        float x = playTabX(tab, &width);
        bool current = tab == table->currentHand && !g_play.handHidden;
        snprintf(text, sizeof text, table->handCount == 1 ? "Hand: %d" : "%d: %d",
                 table->handCount == 1 ? table->hands[0].count : tab + 1, table->hands[tab].count);
        C2D_DrawRectSolid(x + 1, top + 1, 0.5f, width - 2, TABS_H - (current ? 1 : 3),
                          tab == over ? CLR_ACCENT : current ? CLR_BAR : CLR_MAROON_DARK);
        drawTextCentered(text, x + width / 2, middle, fminf(0.42f, (width - 4) / textWidth(text, 1)),
                         tab == over ? COLOR(0, 0, 0) : current ? CLR_TEXT : CLR_GOLD_DARK);
    }
    float x = playTabX(TAB_ADD, &width);
    if (width > 0) {
        C2D_DrawRectSolid(x + 1, top + 1, 0.5f, width - 2, TABS_H - 3, over == TAB_ADD ? CLR_ACCENT : CLR_MAROON_DARK);
        drawTextCentered("+", x + width / 2, middle, 0.5f, CLR_GOLD_DARK);
    }
    drawDeckTab(top, over == TAB_DECK);
    static const char *const names[] = {"Draw X", "Draw 1"};
    for (int i = 0; i < 2; i++) {
        x = playTabX(TAB_DEAL + i, &width);
        drawButton("", x + 1, top + 1, width - 2, TABS_H - 2, false);
        drawTextCentered(names[i], x + width / 2, middle, 0.42f, CLR_TEXT);
    }
}

static void drawBar(void)
{
    int ids[ACTIONS];
    const char *texts[ACTIONS];
    int count = playActions(ids, texts);
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, BAR_H, CLR_PANEL);
    float width, left = playActionX(0, count, &width);
    drawButton("", 1, 1, left - 2, BAR_H - 2, false);
    drawTextCentered("Menu", left / 2, BAR_H / 2, 0.42f, CLR_TEXT);
    for (int i = 0; i < count; i++) {
        float x = playActionX(i, count, &width);
        if (!texts[i][0]) {
            // The points, or the value of the die or counter that the buttons are for
            const TableItem *item = g_settings.showActions && playSelectedItem() >= 0 ? &table->items[playSelectedItem()] : NULL;
            char number[16];
            snprintf(number, sizeof number, "%d", item ? item->value : table->points);
            if (item && playIsRolling(item->id))
                strcpy(number, "...");
            drawTextCentered(number, x + width / 2, BAR_H / 2, fminf(0.55f, (width - 2) / textWidth(number, 1)), CLR_GOLD);
            continue;
        }
        drawButton("", x + 1, 1, width - 2, BAR_H - 2, false);
        drawTextCentered(texts[i], x + width / 2, BAR_H / 2, fminf(0.42f, (width - 6) / textWidth(texts[i], 1)), CLR_TEXT);
    }
}

void playDrawTable(void)
{
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    drawMat();

    int moving = isMoving() ? table->stackCount - 1 : -1;
    TablePlace target = {.kind = ON_TABLE};
    if (moving >= 0 && playAreaAt(g_play.touchX, g_play.touchY) == AREA_TABLE)
        target = tableDropTarget(table, moving);
    drawZones(target.kind == IN_ZONE ? target.index : -1);
    int selected = playSelectedStack();
    for (int i = 0; i < table->stackCount; i++)
        if (i != moving)
            drawStack(i, moving < 0 && i == selected, target.kind == ON_STACK && target.index == i);
    drawNames();
    for (int i = 0; i < table->itemCount; i++)
        drawItem(i);
    playDrawHolders();
    if (g_play.holding && !g_play.dragging)
        drawTextCentered("Drag to move the whole stack", BOTTOM_W / 2, playTableBottom() - 10, 0.45f, CLR_ACCENT);
    if (!g_play.handHidden)
        drawHand();
    drawTabs();
    drawViewer();
    if (moving >= 0)
        drawStack(moving, true, false);
    drawBar();
}

// --- The top screen ---

static void drawOverview(void)
{
    const Game *game = g_play.game;
    char text[96];
    float y = drawText(game->name, 20, 34, 0.7f, CLR_TEXT, TOP_W - 40) + 8;
    if (g_play.client) {
        playDrawPlayers(y);
        return;
    }
    snprintf(text, sizeof text, "%s: %d point%s", g_settings.playerName, table->points, table->points == 1 ? "" : "s");
    drawTextFit(text, 20, y + 10, 0.6f, CLR_ACCENT, TOP_W - 40);
    y += 26;
    for (int i = 0; i < table->handCount; i++) {
        int count = table->hands[i].count;
        snprintf(text, sizeof text, table->handCount == 1 ? "%d card%s in the hand" : "%d card%s in hand %d", count,
                 count == 1 ? "" : "s", i + 1);
        drawText(text, 20 + i / 3 * 180, y + i % 3 * 16, 0.5f, CLR_TEXT, 0);
    }
    drawText("A: draw 1   B: draw X   Y: cards   X: decks\nL / R: points   ZL / ZR: hands\nCircle Pad: move the table   START: menu, help", 20, 184,
             0.5f, CLR_DIM, 0);
}

static void drawItemClose(const TableItem *item)
{
    char text[32];
    bool rolling = playIsRolling(item->id);
    if (item->sides)
        snprintf(text, sizeof text, "Die with %d side%s", item->sides, item->sides == 1 ? "" : "s");
    else
        snprintf(text, sizeof text, "Counter");
    drawText(text, 20, 28, 0.7f, CLR_TEXT, 0);
    snprintf(text, sizeof text, "%d", item->value);
    drawTextCentered(rolling ? "..." : text, TOP_W / 2, 114, 2.6f, CLR_TEXT);
    drawText(item->sides ? "A or double tap: roll   L / R: count\nZL: sides   ZR: value   Y: color   X: delete\nL / R + Circle Pad: turn   B: deselect   START: menu"
                         : "A: value   L / R: count\nY: color   X: delete\nL / R + Circle Pad: turn   B: deselect   START: menu",
             20, 184, 0.5f, CLR_DIM, 0);
}

void playDrawClose(void)
{
    drawBackground(TOP_W, 0, SCREEN_H);
    TablePlace place;
    if (playSelectedItem() >= 0) {
        drawItemClose(&table->items[playSelectedItem()]);
        return;
    }
    if (!playSelectedCard(&place)) {
        drawOverview();
        return;
    }

    const Game *game = g_play.game;
    const TableCard *card = &table->cards[tableCardAt(table, place)];
    bool shown = card->faceUp || g_play.selected.place == VIEWED;
    float scale = fminf(232 / game->cardWidth, 232 / game->cardHeight);
    float width = roundf(game->cardWidth * scale), height = roundf(game->cardHeight * scale);
    float y = floorf((SCREEN_H - height) / 2);
    u32 image = shown ? frontOf(card) : backOf(card);
    if (!drawImage(image, IMAGE_ZOOM, 4, y, width, height) && !drawImage(image, IMAGE_THUMB, 4, y, width, height))
        C2D_DrawRectSolid(4, y, 0.5f, width, height, CLR_BLANK);

    float textX = 4 + width + 12;
    int count = g_play.selected.place == STACK ? table->stacks[place.index].count : 1;
    if (shown)
        drawCardDetails(game, &game->pack.cards[card->card], textX, count > 1 ? 122 : 152);
    else
        drawText("Face down", textX, 8, 0.65f, CLR_TEXT, 0);
    if (count > 1) {
        char text[TABLE_NAME + 16];
        const char *name = tableName(table, place.index);
        snprintf(text, sizeof text, "%s: %d cards", *name ? name : "Stack", count);
        drawTextFit(text, textX, shown ? 154 : 42, 0.45f, CLR_ACCENT, TOP_W - textX - 6);
    }

    const char *help;
    if (g_play.selected.place == HAND)
        help = "A: play\nY: play face down   X: more\nZL / ZR: hands\nB: deselect   START: menu";
    else if (g_play.selected.place == VIEWED)
        help = "A: take into hand\nX: more   B: close\nDrag down: take out\nZL / ZR: hands";
    else if (count > 1)
        help = "A: draw   R: shuffle   X: more\nY: flip top   ZL / ZR: hands\nHold, then drag: move all\nDouble tap: view cards\nB: deselect   START: menu";
    else
        help = "A: take into hand\nY: flip   R: rotate   X: more\nZL / ZR: hands\nB: deselect   START: menu";
    drawText(help, textX, count > 1 ? 168 : 181, 0.42f, CLR_DIM, 0);
}
