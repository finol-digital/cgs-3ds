// SPDX-License-Identifier: MIT

#include "play.h"

#include "table.h"
#include "ui.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HAND_Y 174 // the hand is below, the table above
#define HAND_H (SCREEN_H - HAND_Y)
#define HAND_MARGIN 5
#define TABLE_CARD_W 36
#define TABLE_CARD_H 50
#define HAND_CARD_W 56
#define HAND_CARD_H 56
#define DRAG_DISTANCE 5
#define DOUBLE_TAP_FRAMES 24
#define MENU_ROW_H 50
#define MENU_Y 45

typedef enum { NOTHING, STACK, HAND } Place;

typedef struct {
    Place place;
    int index;
} Selection;

static const char *const s_menu[] = {"Keep playing", "Deal again", "Leave the game"};
#define MENU_ROWS (int)(sizeof s_menu / sizeof *s_menu)

static struct {
    const Game *game;
    Table table;
    float scale;        // pixels per inch on the table
    float viewX, viewY; // table position in the middle of the visible part
    float handW, handH; // card size in the hand
    Selection selected;

    bool menu;
    int menuRow;

    // Touch. While dragging, the moved stack is the topmost one.
    bool touching, dragging;
    Selection touched;
    int startX, startY, touchX, touchY;
    float grabX, grabY; // from the touch to the center of the stack, in pixels
    int sinceTap;       // frames since the last tap
} s;

// --- Layout ---

static float screenX(float x)
{
    return BOTTOM_W / 2 + (x - s.viewX) * s.scale;
}

static float screenY(float y)
{
    return HAND_Y / 2 + (y - s.viewY) * s.scale;
}

static float tableX(float x)
{
    return (x - BOTTOM_W / 2) / s.scale + s.viewX;
}

static float tableY(float y)
{
    return (y - HAND_Y / 2) / s.scale + s.viewY;
}

static float clamp(float value, float low, float high)
{
    return fmaxf(low, fminf(high, value));
}

static void moveView(float x, float y)
{
    // Up to the edge of the mat, plus a little so that cards on the edge are fully visible.
    const TableLayout *layout = &s.table.layout;
    float margin = fmaxf(layout->cardWidth, layout->cardHeight) / 2 + 0.2f;
    float limitX = fmaxf(0, layout->matWidth / 2 + margin - BOTTOM_W / 2 / s.scale);
    float limitY = fmaxf(0, layout->matHeight / 2 + margin - HAND_Y / 2 / s.scale);
    s.viewX = clamp(x, -limitX, limitX);
    s.viewY = clamp(y, -limitY, limitY);
}

static float handSpacing(void)
{
    int count = s.table.handCount;
    float room = BOTTOM_W - 2 * HAND_MARGIN - s.handW;
    return count > 1 ? fminf(s.handW + 4, room / (count - 1)) : 0;
}

static float handX(int index)
{
    float width = handSpacing() * (s.table.handCount - 1) + s.handW;
    return (BOTTOM_W - width) / 2 + index * handSpacing();
}

static int handAt(float x)
{
    for (int i = s.table.handCount - 1; i >= 0; i--)
        if (x >= handX(i) && x < handX(i) + s.handW)
            return i;
    return -1;
}

// The index a card dropped into the hand gets.
static int handGap(float x)
{
    int index = 0;
    while (index < s.table.handCount && x > handX(index) + fminf(s.handW, handSpacing() ? handSpacing() : s.handW) / 2)
        index++;
    return index;
}

// --- Selection ---

static void selectStack(int stack)
{
    s.selected = (Selection){STACK, stack};
}

static void selectHand(int index)
{
    if (index >= s.table.handCount)
        index = s.table.handCount - 1;
    s.selected = index >= 0 ? (Selection){HAND, index} : (Selection){NOTHING, 0};
}

static TableCard *selectedCard(void)
{
    if (s.selected.place == STACK)
        return &s.table.cards[s.table.stacks[s.selected.index].top];
    if (s.selected.place == HAND)
        return &s.table.cards[s.table.hand[s.selected.index]];
    return NULL;
}

static void selectionCenter(Selection selection, float *x, float *y)
{
    if (selection.place == HAND) {
        *x = handX(selection.index) + s.handW / 2;
        *y = HAND_Y + HAND_H / 2;
    } else {
        *x = screenX(s.table.stacks[selection.index].x);
        *y = fminf(screenY(s.table.stacks[selection.index].y), HAND_Y - 1);
    }
}

// Selects the nearest card in the direction, preferring those straight ahead.
static void moveSelection(int dx, int dy)
{
    if (s.selected.place == NOTHING) {
        if (s.table.handCount > 0)
            selectHand(0);
        else if (s.table.stackCount > 0)
            selectStack(s.table.stackCount - 1);
    } else {
        float fromX, fromY, best = INFINITY;
        Selection next = s.selected;
        selectionCenter(s.selected, &fromX, &fromY);
        for (int i = 0; i < s.table.stackCount + s.table.handCount; i++) {
            Selection other = i < s.table.stackCount ? (Selection){STACK, i}
                                                     : (Selection){HAND, i - s.table.stackCount};
            // Left and right stay in the hand.
            if (dx && (other.place == HAND) != (s.selected.place == HAND))
                continue;
            float x, y;
            selectionCenter(other, &x, &y);
            float ahead = (x - fromX) * dx + (y - fromY) * dy;
            float aside = fabsf((x - fromX) * dy) + fabsf((y - fromY) * dx);
            if (ahead > 0.5f && ahead + 2 * aside < best) {
                best = ahead + 2 * aside;
                next = other;
            }
        }
        s.selected = next;
    }

    if (s.selected.place == STACK) {
        const TableStack *stack = &s.table.stacks[s.selected.index];
        float roomX = BOTTOM_W / 2 / s.scale - s.table.layout.cardWidth;
        float roomY = HAND_Y / 2 / s.scale - s.table.layout.cardHeight / 2;
        moveView(clamp(s.viewX, stack->x - roomX, stack->x + roomX),
                 clamp(s.viewY, stack->y - roomY, stack->y + roomY));
    }
}

// --- Actions ---

const char *playStart(const Game *game)
{
    memset(&s, 0, sizeof s);
    s.game = game;
    if (game->startDeckCount == 0)
        return "This game has no deck to play with. Press Y to browse its cards.";

    s.scale = fminf(TABLE_CARD_W / game->cardWidth, TABLE_CARD_H / game->cardHeight);
    float handScale = fminf(HAND_CARD_W / game->cardWidth, HAND_CARD_H / game->cardHeight);
    s.handW = roundf(game->cardWidth * handScale);
    s.handH = roundf(game->cardHeight * handScale);

    TableLayout layout = {game->cardWidth, game->cardHeight, game->matWidth, game->matHeight,
                          game->gridX,     game->gridY};
#ifdef SELFTEST
    u64 seed = 1;
#else
    u64 seed = svcGetSystemTick() ^ osGetTime() << 32;
#endif
    tableClear(&s.table, &layout, seed);
    moveView(0, 0);

    // In the top left corner of the view, side by side.
    float x = tableX(0) + game->cardWidth / 2 + 0.4f, y = tableY(0) + game->cardHeight / 2 + 0.4f;
    for (int i = 0; i < game->startDeckCount; i++) {
        int deck = tableAddDeck(&s.table, &game->pack, game->startDecks[i], x, y);
        if (deck < 0)
            return "This game's starting deck is empty or too large";
        tableShuffle(&s.table, deck);
        s.table.stacks[deck].x = ceilf(x / game->gridX) * game->gridX;
        s.table.stacks[deck].y = ceilf(y / game->gridY) * game->gridY;
        x += game->cardWidth + 2 * game->gridX;
    }
    // Leave at least one card, so that there is a deck to draw from.
    for (int i = 0; i < game->startHand && s.table.stacks[0].count > 1; i++)
        tableDraw(&s.table, 0, s.table.handCount);
    selectStack(0);
    return NULL;
}

// Finds a place for a card from the hand that covers no other card, in reading order.
static void findSpace(float *x, float *y)
{
    const TableLayout *layout = &s.table.layout;
    float left = tableX(0) + layout->cardWidth / 2, right = tableX(BOTTOM_W) - layout->cardWidth / 2;
    float top = tableY(0) + layout->cardHeight / 2, bottom = tableY(HAND_Y) - layout->cardHeight / 2;
    float limitX = layout->matWidth / 2, limitY = layout->matHeight / 2;
    for (*y = ceilf(fmaxf(top, -limitY) / layout->gridY) * layout->gridY; *y <= fminf(bottom, limitY);
         *y += layout->gridY)
        for (*x = ceilf(fmaxf(left, -limitX) / layout->gridX) * layout->gridX; *x <= fminf(right, limitX);
             *x += layout->gridX) {
            bool free = true;
            for (int i = 0; i < s.table.stackCount && free; i++) {
                const TableStack *stack = &s.table.stacks[i];
                bool turned = fabsf(sinf(C3D_AngleFromDegrees(stack->rotation))) > 0.5f;
                float width = turned ? layout->cardHeight : layout->cardWidth;
                float height = turned ? layout->cardWidth : layout->cardHeight;
                free = fabsf(stack->x - *x) >= (width + layout->cardWidth) / 2 ||
                       fabsf(stack->y - *y) >= (height + layout->cardHeight) / 2;
            }
            if (free)
                return;
        }
    *x = s.viewX;
    *y = s.viewY;
}

static void playFromHand(int index, bool faceUp)
{
    float x, y;
    findSpace(&x, &y);
    tableDrop(&s.table, tablePlay(&s.table, index, faceUp, x, y));
    selectHand(index); // the next card, so that several can be played in a row
}

static void drawFrom(int stack)
{
    bool last = s.table.stacks[stack].count == 1;
    tableDraw(&s.table, stack, s.table.handCount);
    if (last)
        selectHand(s.table.handCount - 1);
}

static void actOnSelected(const Input *input)
{
    int index = s.selected.index;
    if (s.selected.place == HAND) {
        if (input->down & KEY_A)
            playFromHand(index, true);
        else if (input->down & KEY_Y)
            playFromHand(index, false);
    } else if (s.selected.place == STACK) {
        if (input->down & KEY_A)
            drawFrom(index);
        else if (input->down & KEY_Y)
            (input->held & KEY_L ? tableTurnOver : tableFlipTop)(&s.table, index);
        else if (input->down & KEY_X)
            tableRotate(&s.table, index, s.game->rotation);
        else if (input->down & KEY_R)
            tableShuffle(&s.table, index);
    }
}

// --- Touch ---

static void startDrag(bool wholeStack)
{
    int index = s.touched.index;
    if (s.touched.place == HAND) {
        // Hand cards are larger, so just center the card on the stylus.
        index = tablePlay(&s.table, index, true, tableX(s.touchX), tableY(s.touchY));
        s.grabX = s.grabY = 0;
    } else {
        s.grabX = screenX(s.table.stacks[index].x) - s.startX;
        s.grabY = screenY(s.table.stacks[index].y) - s.startY;
        index = (wholeStack ? tableRaise : tableSplitTop)(&s.table, index);
    }
    s.dragging = true;
    selectStack(index);
}

static void endDrag(void)
{
    int stack = s.table.stackCount - 1;
    s.dragging = false;
    if (s.touchY >= HAND_Y) {
        int index = handGap(s.touchX);
        tableTakeAll(&s.table, stack, index);
        selectHand(index);
    } else {
        selectStack(tableDrop(&s.table, stack));
    }
}

static void tap(void)
{
    bool again = s.sinceTap < DOUBLE_TAP_FRAMES && s.touched.place == s.selected.place &&
                 s.touched.index == s.selected.index;
    s.selected = s.touched;
    s.sinceTap = again ? DOUBLE_TAP_FRAMES : 0;
    if (!again || s.selected.place != STACK)
        return;
    if (s.game->rotateByDefault)
        tableRotate(&s.table, s.selected.index, s.game->rotation);
    else
        tableFlipTop(&s.table, s.selected.index);
}

static void updateTouch(const Input *input)
{
    if (s.sinceTap < DOUBLE_TAP_FRAMES)
        s.sinceTap++;
    if (input->down & KEY_TOUCH) {
        s.touching = true;
        s.startX = s.touchX = input->touch.px;
        s.startY = s.touchY = input->touch.py;
        int index = s.startY >= HAND_Y ? handAt(s.startX)
                                       : tableStackAt(&s.table, tableX(s.startX), tableY(s.startY));
        s.touched = index < 0 ? (Selection){NOTHING, 0} : (Selection){s.startY >= HAND_Y ? HAND : STACK, index};
    } else if (s.touching && (input->held & KEY_TOUCH)) {
        s.touchX = input->touch.px;
        s.touchY = input->touch.py;
        if (!s.dragging && s.touched.place != NOTHING &&
            (abs(s.touchX - s.startX) > DRAG_DISTANCE || abs(s.touchY - s.startY) > DRAG_DISTANCE))
            startDrag(input->held & KEY_L);
    } else if (s.touching) {
        s.touching = false;
        if (s.dragging)
            endDrag();
        else if (abs(s.touchX - s.startX) <= DRAG_DISTANCE && abs(s.touchY - s.startY) <= DRAG_DISTANCE)
            tap();
    }

    if (s.dragging) {
        // Every frame, as the Circle Pad may move the table underneath.
        TableStack *stack = &s.table.stacks[s.table.stackCount - 1];
        stack->x = tableX(s.touchX + s.grabX);
        stack->y = tableY(s.touchY + s.grabY);
    }
}

static bool updateMenu(const Input *input)
{
    bool choose = input->down & KEY_A;
    if ((input->down & KEY_DOWN) && s.menuRow + 1 < MENU_ROWS)
        s.menuRow++;
    if ((input->down & KEY_UP) && s.menuRow > 0)
        s.menuRow--;
    if (input->down & KEY_TOUCH) {
        int y = input->touch.py - MENU_Y;
        if (y >= 0 && y / MENU_ROW_H < MENU_ROWS) {
            s.menuRow = y / MENU_ROW_H;
            choose = true;
        }
    }
    if (input->down & (KEY_B | KEY_START))
        s.menu = false;
    else if (choose && s.menuRow == 0)
        s.menu = false;
    else if (choose && s.menuRow == 1)
        playStart(s.game);
    else if (choose)
        return false;
    return true;
}

bool playUpdate(const Input *input)
{
    if (s.menu)
        return updateMenu(input);

    float dx = abs(input->circle.dx) > 20 ? input->circle.dx / 25.0f : 0;
    float dy = abs(input->circle.dy) > 20 ? input->circle.dy / 25.0f : 0;
    if (dx != 0 || dy != 0)
        moveView(s.viewX + dx / s.scale, s.viewY - dy / s.scale);

    updateTouch(input);
    if (s.touching)
        return true; // buttons wait, so that the touched card stays the one that moves

    if (input->down & (KEY_B | KEY_START)) {
        s.menu = true;
        s.menuRow = 0;
    } else if (input->repeat & (KEY_DLEFT | KEY_DRIGHT)) {
        moveSelection(input->repeat & KEY_DLEFT ? -1 : 1, 0);
    } else if (input->repeat & (KEY_DUP | KEY_DDOWN)) {
        moveSelection(0, input->repeat & KEY_DUP ? -1 : 1);
    } else {
        actOnSelected(input);
    }
    return true;
}

// --- Drawing ---

static u32 backOf(const TableCard *card)
{
    const Pack *pack = &s.game->pack;
    u32 back = pack->cards[card->card].back;
    return back == PACK_NONE ? s.game->cardBack : pack->backs[back].image;
}

static u32 frontOf(const TableCard *card)
{
    return s.game->pack.cards[card->card].image;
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

// Its bottom right corner is at the given point.
static void drawBadge(int number, float right, float bottom)
{
    char text[8];
    snprintf(text, sizeof text, "%d", number);
    float width = 5 + 7 * strlen(text);
    C2D_DrawRectSolid(right - width, bottom - 14, 0.5f, width, 14, C2D_Color32(0, 0, 0, 0xC0));
    drawText(text, right - width + 3, bottom - 14, 0.45f, CLR_TEXT, 0);
}

static void drawStack(int index, bool selected)
{
    const TableStack *stack = &s.table.stacks[index];
    const TableCard *top = &s.table.cards[stack->top];
    float width = roundf(s.table.layout.cardWidth * s.scale), height = roundf(s.table.layout.cardHeight * s.scale);
    // Whole pixels, so that cards look sharp and do not shimmer.
    float x = floorf(screenX(stack->x) - width / 2) + width / 2;
    float y = floorf(screenY(stack->y) - height / 2) + height / 2;
    float reach = width + height;
    if (x < -reach || x > BOTTOM_W + reach || y < -reach || y > SCREEN_H + reach)
        return;

    // The edges of up to two cards underneath.
    for (int i = stack->count > 3 ? 2 : stack->count > 1 ? 1 : 0; i > 0; i--)
        drawRotatedRect(x + i * 2, y + i * 2, width, height, stack->rotation,
                        i == 1 ? COLOR(0xD0, 0xD0, 0xD0) : COLOR(0x90, 0x90, 0x90));
    drawRotatedRect(x, y, width + (selected ? 6 : 2), height + (selected ? 6 : 2), stack->rotation,
                    selected ? CLR_SELECTED : COLOR(0x20, 0x20, 0x20));
    u32 image = top->faceUp ? frontOf(top) : backOf(top);
    if (!drawImageRotated(image, IMAGE_THUMB, x, y, width, height, stack->rotation))
        drawRotatedRect(x, y, width, height, stack->rotation, CLR_BLANK);
    if (stack->count > 1)
        drawBadge(stack->count, x + s.table.layout.cardWidth * s.scale / 2, y + s.table.layout.cardHeight * s.scale / 2);

    // Have the other side ready for when the card is flipped or drawn.
    C2D_Image ignored;
    if (!top->faceUp)
        imageGet(frontOf(top), IMAGE_THUMB, &ignored);
}

static void drawHand(void)
{
    C2D_DrawRectSolid(0, HAND_Y, 0.5f, BOTTOM_W, HAND_H, CLR_BAR);
    float y = HAND_Y + floorf((HAND_H - s.handH) / 2);
    if (s.table.handCount == 0 && !s.dragging)
        drawText("Drag cards here to hold them", 70, HAND_Y + 24, 0.5f, CLR_DIM, 0);
    for (int i = 0; i < s.table.handCount; i++) {
        float x = floorf(handX(i));
        bool selected = s.selected.place == HAND && s.selected.index == i;
        float lift = selected ? 3 : 0, border = selected ? 2 : 1;
        C2D_DrawRectSolid(x - border, y - lift - border, 0.5f, s.handW + 2 * border, s.handH + 2 * border,
                          selected ? CLR_SELECTED : COLOR(0x20, 0x20, 0x20));
        if (!drawImage(frontOf(&s.table.cards[s.table.hand[i]]), IMAGE_THUMB, x, y - lift, s.handW, s.handH))
            C2D_DrawRectSolid(x, y - lift, 0.5f, s.handW, s.handH, CLR_BLANK);
    }
    if (s.dragging && s.touchY >= HAND_Y) {
        // Where the card will go.
        int gap = handGap(s.touchX);
        float x = s.table.handCount == 0 ? BOTTOM_W / 2
                  : gap < s.table.handCount ? handX(gap) - 2
                                            : handX(gap - 1) + s.handW + 2;
        C2D_DrawRectSolid(x - 1, HAND_Y + 2, 0.5f, 3, HAND_H - 4, CLR_SELECTED);
    }
}

static void drawMenu(void)
{
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, C2D_Color32(0, 0, 0, 0xA0));
    for (int i = 0; i < MENU_ROWS; i++) {
        bool selected = i == s.menuRow;
        C2D_DrawRectSolid(50, MENU_Y + i * MENU_ROW_H + 4, 0.5f, BOTTOM_W - 100, MENU_ROW_H - 8,
                          selected ? CLR_SELECTED : CLR_BLANK);
        drawText(s_menu[i], 66, MENU_Y + i * MENU_ROW_H + 15, 0.6f, selected ? COLOR(0, 0, 0) : CLR_TEXT, 0);
    }
}

void playDrawBottom(void)
{
    const TableLayout *layout = &s.table.layout;
    float margin = fmaxf(layout->cardWidth, layout->cardHeight) / 2 + 0.1f;
    float left = screenX(-layout->matWidth / 2 - margin), right = screenX(layout->matWidth / 2 + margin);
    float top = screenY(-layout->matHeight / 2 - margin), bottom = screenY(layout->matHeight / 2 + margin);
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, CLR_BAR);
    C2D_DrawRectSolid(left, top, 0.5f, right - left, bottom - top, CLR_TABLE);

    int moving = s.dragging ? s.table.stackCount - 1 : -1;
    int target = moving >= 0 && s.touchY < HAND_Y ? tableDropTarget(&s.table, moving) : -1;
    for (int i = 0; i < s.table.stackCount; i++)
        if (i != moving)
            drawStack(i, target == i || (moving < 0 && s.selected.place == STACK && s.selected.index == i));
    drawHand();
    if (moving >= 0)
        drawStack(moving, false);
    if (s.menu)
        drawMenu();
}

void playDrawTop(void)
{
    const TableCard *card = selectedCard();
    if (!card) {
        drawText(s.game->name, 20, 20, 0.7f, CLR_TEXT, TOP_W - 40);
        drawText("Tap a card to see it here.\nDrag cards to move them.", 20, 70, 0.6f, CLR_TEXT, 0);
        drawText("Circle Pad: move the table   B: menu", 20, 212, 0.5f, CLR_DIM, 0);
        return;
    }

    float scale = fminf(232 / s.game->cardWidth, 232 / s.game->cardHeight);
    float width = roundf(s.game->cardWidth * scale), height = roundf(s.game->cardHeight * scale);
    float y = floorf((SCREEN_H - height) / 2);
    u32 image = card->faceUp ? frontOf(card) : backOf(card);
    if (!drawImage(image, IMAGE_ZOOM, 4, y, width, height) && !drawImage(image, IMAGE_THUMB, 4, y, width, height))
        C2D_DrawRectSolid(4, y, 0.5f, width, height, CLR_BLANK);

    float textX = 4 + width + 12;
    int count = s.selected.place == STACK ? s.table.stacks[s.selected.index].count : 1;
    if (card->faceUp)
        drawCardDetails(s.game, &s.game->pack.cards[card->card], textX, count > 1 ? 122 : 165);
    else
        drawText("Face down", textX, 8, 0.65f, CLR_TEXT, 0);
    if (count > 1) {
        char text[32];
        snprintf(text, sizeof text, "%d cards in this stack", count);
        drawText(text, textX, card->faceUp ? 146 : 34, 0.45f, CLR_SELECTED, 0);
    }

    const char *help;
    if (s.selected.place == HAND)
        help = "A: play\nY: play face down\nD-pad: select  B: menu";
    else if (count > 1)
        help = "A: draw  R: shuffle\nY: flip top card  X: rotate\nHold L + drag: move all\n"
               "Hold L + Y: turn all over\nB: menu";
    else
        help = "A: take into hand\nY: flip  X: rotate\nD-pad: select  B: menu";
    drawText(help, textX, count > 1 ? 168 : 194, 0.42f, CLR_DIM, 0);
}
