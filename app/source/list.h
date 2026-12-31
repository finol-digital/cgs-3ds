// SPDX-License-Identifier: MIT
//
// A list of things to choose from, over the rest of the bottom screen. It scrolls if it is long.

#pragma once

#include "ui.h"

#define LIST_MAX 80
#define LIST_TEXT 80

typedef struct {
    char title[LIST_TEXT * 2];
    int count, columns, focus;
    struct {
        int id;
        char text[LIST_TEXT];
    } rows[LIST_MAX];
    Scroll scroll;
} List;

// Starts an empty list with one or two columns.
void listStart(List *list, const char *title, int columns);
void listAdd(List *list, int id, const char *format, ...) __attribute__((format(printf, 3, 4)));

#define LIST_OPEN (-1)
#define LIST_CLOSED (-2)
int listUpdate(List *list, const Input *input); // one of these, or the id of what was chosen
void listDraw(const List *list);
