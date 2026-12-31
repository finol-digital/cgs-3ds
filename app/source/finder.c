// SPDX-License-Identifier: MIT

#include "finder.h"

#include "filter.h"
#include "images.h"
#include "settings.h"
#include "ui.h"

#include <stdlib.h>
#include <string.h>

static void find(Finder *finder)
{
    filtersFormat(&finder->filters, finder->query, sizeof finder->query);
    finder->count = searchCards(&finder->search, &finder->filters, g_settings.hideReprints, finder->cards);
}

bool finderOpen(Finder *finder, Game *game)
{
    memset(finder, 0, sizeof *finder);
    finder->game = game;
    finder->cards = malloc((game->pack.cardCount + 1) * sizeof *finder->cards);
    if (!finder->cards || !searchOpen(&finder->search, game)) {
        finderClose(finder);
        return false;
    }
    find(finder);
    return true;
}

void finderClose(Finder *finder)
{
    searchClose(&finder->search);
    free(finder->cards);
    finder->cards = NULL;
}

static void searchHint(const Finder *finder, char *out, size_t size)
{
    snprintf(out, size, "Search %s cards", finder->game->name);
}

bool finderType(Finder *finder)
{
    char hint[GAME_TEXT + 16];
    searchHint(finder, hint, sizeof hint);
    if (!inputText(hint, finder->query, sizeof finder->query, false))
        return false;
    filtersParse(&finder->filters, finder->query);
    find(finder);
    return true;
}

void finderFilter(Finder *finder)
{
    finder->filtering = true;
    filterOpen(finder->game, &finder->filters);
}

bool finderUpdate(Finder *finder, const Input *input)
{
    FilterResult result = filterUpdate(input);
    finder->filtering = result == FILTER_OPEN || result == FILTER_LANGUAGE;
    if (result == FILTER_LANGUAGE) {
        imagesSetSource(NULL, NULL); // it reads from the pack on another thread
        gameSetLanguage(finder->game, settingsLanguage());
        imagesSetPack(&finder->game->pack);
        filterLayout();
    }
    if (result != FILTER_OPEN)
        settingsSave();
    if (result == FILTER_SEARCH)
        find(finder);
    return result == FILTER_SEARCH;
}

void finderDrawBar(const Finder *finder, float x, float y, float width, float height)
{
    bool empty = !finder->query[0];
    float funnel = x + width - FINDER_FUNNEL_W, centerY = y + height / 2;
    C2D_DrawRectSolid(x, y, 0.5f, width, height, CLR_FIELD);
    char hint[GAME_TEXT + 16];
    searchHint(finder, hint, sizeof hint);
    drawTextFit(empty ? hint : finder->query, x + 6, centerY, 0.48f, empty ? CLR_PLACEHOLDER : CLR_FIELD_TEXT,
                width - FINDER_FUNNEL_W - 12);
    C2D_DrawRectSolid(funnel, y, 0.5f, 1, height, CLR_PLACEHOLDER);
    // A funnel, in color while there are filters
    u32 color = empty ? CLR_FIELD_TEXT : CLR_MAROON;
    float middle = funnel + FINDER_FUNNEL_W / 2;
    C2D_DrawTriangle(middle - 8, centerY - 7, color, middle + 8, centerY - 7, color, middle, centerY + 3, color, 0.5f);
    C2D_DrawRectSolid(middle - 2, centerY - 2, 0.5f, 4, 10, color);
}
