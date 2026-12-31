// SPDX-License-Identifier: MIT

#include "cardview.h"

#include "ui.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HINTS_Y 204

void cardViewShow(CardView *view, const Game *game, u32 card)
{
    if (view->game != game || view->card != card)
        *view = (CardView){.game = game, .card = card};
}

// The image on the current side, and the id of the back if it is a named one.
static u32 sideImage(const CardView *view, const char **backName)
{
    const Pack *pack = &view->game->pack;
    const PackCard *card = &pack->cards[view->card];
    *backName = NULL;
    if (view->side == 0)
        return card->image;
    int side = 0;
    for (u32 i = 0; i < pack->cardCount; i++) {
        const PackCard *other = &pack->cards[i];
        if (other->row != card->row || ++side != view->side)
            continue;
        if (other->back == PACK_NONE)
            return view->game->cardBack;
        *backName = packString(pack, pack->backs[other->back].id);
        return pack->backs[other->back].image;
    }
    return PACK_NONE;
}

void cardViewFlip(CardView *view)
{
    const Pack *pack = &view->game->pack;
    int sides = 1;
    for (u32 i = 0; i < pack->cardCount; i++)
        sides += pack->cards[i].row == pack->cards[view->card].row;
    view->side = (view->side + 1) % sides;
}

void cardViewUpdate(CardView *view, const Input *input)
{
    if (input->down & (KEY_CPAD_LEFT | KEY_CPAD_RIGHT))
        cardViewFlip(view);
    float stick = abs(input->circle.dy) > 20 ? input->circle.dy / 20.0f : 0;
    view->textY = fmaxf(0, fminf(view->textHidden, view->textY - stick));
}

static float drawLine(const char *label, const char *value, float x, float y, float width)
{
    static char line[2048];
    snprintf(line, sizeof line, "%s: %s", label, value);
    return drawText(line, x, y, 0.48f, CLR_TEXT, width) + 1;
}

static void drawDetails(CardView *view, const char *backName, float x, const char *hints)
{
    const Game *game = view->game;
    const Pack *pack = &game->pack;
    const PackCard *card = &pack->cards[view->card];
    float width = TOP_W - x - 8, start = floorf(6 - view->textY);
    C2D_DrawRectSolid(x - 6, 0, 0.5f, TOP_W - x + 6, SCREEN_H, CLR_PANEL);
    float y = drawText(packCardName(pack, card), x, start, 0.62f, CLR_GOLD, width) + 4;
    const char *set = packSetName(pack, card->set), *code = packString(pack, pack->sets[card->set].code);
    char setText[256];
    snprintf(setText, sizeof setText, strcmp(set, code) == 0 ? "%s" : "%s (%s)", set, code);
    y = drawLine("Set", setText, x, y, width);
    y = drawLine("Id", packString(pack, card->id), x, y, width);
    for (u32 i = 0; i < game->propertyCount; i++)
        if (game->properties[i].type != PROPERTY_OBJECT) // not in packs
            y = drawLine(game->properties[i].display, packPropertyText(pack, card, i), x, y, width);
    if (backName)
        y = drawLine("Back", backName, x, y, width);
    view->textHidden = fmaxf(0, y - start + 6 - HINTS_Y);

    C2D_DrawRectSolid(x - 6, HINTS_Y, 0.5f, TOP_W - x + 6, SCREEN_H - HINTS_Y, CLR_PANEL);
    if (view->textHidden > 0) {
        float bar = HINTS_Y * HINTS_Y / (HINTS_Y + view->textHidden);
        C2D_DrawRectSolid(TOP_W - 3, (HINTS_Y - bar) * view->textY / view->textHidden, 0.5f, 3, bar, CLR_GOLD_DARK);
    }
    C2D_DrawRectSolid(x, HINTS_Y, 0.5f, width, 1, CLR_GOLD_DARK);
    drawText(hints, x, HINTS_Y + 5, 0.42f, CLR_GOLD_DARK, 0);
}

void cardViewDraw(CardView *view, const char *hints)
{
    const Game *game = view->game;
    const char *backName;
    u32 image = sideImage(view, &backName);
    float scale = fminf(232 / game->cardWidth, 232 / game->cardHeight);
    float width = roundf(game->cardWidth * scale), height = roundf(game->cardHeight * scale);
    float y = floorf((SCREEN_H - height) / 2);
    if (!drawImage(image, IMAGE_ZOOM, 4, y, width, height) && !drawImage(image, IMAGE_THUMB, 4, y, width, height))
        C2D_DrawRectSolid(4, y, 0.5f, width, height, CLR_MAROON_DARK);
    drawDetails(view, backName, 4 + width + 12, hints);
}
