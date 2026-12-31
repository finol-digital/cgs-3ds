// SPDX-License-Identifier: MIT

#include "list.h"

#include "text.h"

#include <math.h>
#include <stdarg.h>
#include <string.h>

#define PANEL_X 14
#define PANEL_W (BOTTOM_W - 2 * PANEL_X)
#define TITLE 26
#define ROW 29
#define MARGIN 6
#define MAX_VIEW (SCREEN_H - TITLE - MARGIN) // a long list fills the screen, which cuts off its rows

void listStart(List *list, const char *title, int columns)
{
    memset(list, 0, sizeof *list);
    textCopy(list->title, sizeof list->title, title, strlen(title));
    list->columns = columns;
}

void listAdd(List *list, int id, const char *format, ...)
{
    if (list->count == LIST_MAX)
        return;
    char text[LIST_TEXT * 2];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    textCopy(list->rows[list->count].text, LIST_TEXT, text, strlen(text));
    list->rows[list->count++].id = id;
}

// --- Layout ---

static float contentHeight(const List *list)
{
    return (list->count + list->columns - 1) / list->columns * ROW;
}

static float viewHeight(const List *list)
{
    return fminf(contentHeight(list), MAX_VIEW);
}

static float viewTop(const List *list)
{
    return floorf((SCREEN_H - TITLE - viewHeight(list) - MARGIN) / 2) + TITLE;
}

static float rowWidth(const List *list)
{
    return (PANEL_W - 2 * MARGIN) / list->columns;
}

// --- Input ---

int listUpdate(List *list, const Input *input)
{
    int before = list->focus, columns = list->columns;
    if ((input->repeat & KEY_DOWN) && list->count > 0)
        list->focus = list->focus + columns < list->count                   ? list->focus + columns
                      : list->focus / columns < (list->count - 1) / columns ? list->count - 1
                                                                            : list->focus % columns;
    else if ((input->repeat & KEY_UP) && list->focus >= columns)
        list->focus -= columns;
    else if ((input->repeat & KEY_UP) && list->count > 0)
        list->focus = list->count - 1;
    if (columns > 1 && (input->repeat & KEY_RIGHT) && list->focus % columns == 0 && list->focus + 1 < list->count)
        list->focus++;
    if (columns > 1 && (input->repeat & KEY_LEFT) && list->focus % columns > 0)
        list->focus--;
    if (list->focus != before)
        scrollShow(&list->scroll, list->focus / columns * ROW, ROW, viewHeight(list));

    int chosen = input->down & KEY_A ? list->focus : -1;
    if (scrollTouch(&list->scroll, input, contentHeight(list) - viewHeight(list))) {
        float x = list->scroll.startX - PANEL_X - MARGIN, y = list->scroll.startY - viewTop(list);
        if (x < -MARGIN || x > PANEL_W || y < -TITLE || y > viewHeight(list) + MARGIN)
            return LIST_CLOSED;
        int column = x / rowWidth(list), row = (y + list->scroll.position) / ROW;
        if (x >= 0 && y >= 0 && y < viewHeight(list) && column < columns)
            chosen = row * columns + column;
    }
    if (input->down & (KEY_B | KEY_START))
        return LIST_CLOSED;
    if (chosen < 0 || chosen >= list->count)
        return LIST_OPEN;
    list->focus = chosen;
    return list->rows[chosen].id;
}

// --- Drawing ---

void listDraw(const List *list)
{
    float top = viewTop(list), height = viewHeight(list), width = rowWidth(list);
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, C2D_Color32(0, 0, 0, 0xA0));
    C2D_DrawRectSolid(PANEL_X, top - TITLE, 0.5f, PANEL_W, height + TITLE + MARGIN, CLR_GOLD_DARK);
    C2D_DrawRectSolid(PANEL_X + 1, top - TITLE + 1, 0.5f, PANEL_W - 2, height + TITLE + MARGIN - 2, CLR_PANEL);
    for (int i = 0; i < list->count; i++) {
        float x = PANEL_X + MARGIN + i % list->columns * width;
        float y = floorf(top + i / list->columns * ROW - list->scroll.position);
        if (y <= top - ROW || y >= top + height)
            continue;
        drawButton("", x + 1, y + 1, width - 2, ROW - 3, i == list->focus);
        float size = fmaxf(0.4f, fminf(0.48f, (width - 14) / textWidth(list->rows[i].text, 1)));
        drawTextFit(list->rows[i].text, x + 7, y + ROW / 2 - 1, size, CLR_TEXT, width - 14);
    }
    // Over rows that are scrolled halfway out
    C2D_DrawRectSolid(PANEL_X + 1, top - TITLE + 1, 0.5f, PANEL_W - 2, TITLE - 1, CLR_PANEL);
    C2D_DrawRectSolid(PANEL_X + 1, top + height, 0.5f, PANEL_W - 2, MARGIN - 1, CLR_PANEL);
    float size = fmaxf(0.42f, fminf(0.52f, (PANEL_W - 20) / textWidth(list->title, 1)));
    drawTextFit(list->title, PANEL_X + 10, top - TITLE / 2, size, CLR_GOLD, PANEL_W - 20);
    float hidden = contentHeight(list) - height;
    if (hidden > 0) {
        float bar = height * height / contentHeight(list);
        C2D_DrawRectSolid(PANEL_X + PANEL_W - 5, top + (height - bar) * list->scroll.position / hidden, 0.5f, 3, bar,
                          CLR_GOLD_DARK);
    }
}
