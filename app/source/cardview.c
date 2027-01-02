// SPDX-License-Identifier: MIT

#include "cardview.h"

#include "ui.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HINT_H 13 // of a line
#define NOTE_H 15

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
    float stick = abs(input->circle.dy) > 20 ? input->circle.dy / 20.0f : 0;
    view->textY = fmaxf(0, fminf(view->textHidden, view->textY - stick));
}

static float drawLine(const char *name, const char *value, float x, float y, float width)
{
    return drawProperty(name, value, x, y, 0.48f, width) + 1;
}

// Returns the y position below the text.
static float drawProperties(const CardView *view, const char *backName, bool all, float x, float y, float width)
{
    const Game *game = view->game;
    const Pack *pack = &game->pack;
    const PackCard *card = &pack->cards[view->card];
    y = drawText(packCardName(pack, card), x, y, 0.62f, CLR_GOLD, width) + 4;
    const char *set = packSetName(pack, card->set), *code = packString(pack, pack->sets[card->set].code);
    char setText[256];
    snprintf(setText, sizeof setText, strcmp(set, code) == 0 ? "%s" : "%s (%s)", set, code);
    y = drawLine("Set", setText, x, y, width);
    if (all)
        y = drawLine("Id", packString(pack, card->id), x, y, width);
    for (u32 i = 0; i < game->propertyCount; i++) {
        const char *value = packPropertyText(pack, card, i);
        if (game->properties[i].type != PROPERTY_OBJECT && (all || *value)) // objects are not in packs
            y = drawLine(game->properties[i].display, value, x, y, width);
    }
    return backName ? drawLine("Back", backName, x, y, width) : y;
}

// Everything right of the image: the text, and over its end the note and hints.
static void drawDetails(CardView *view, const char *backName, bool known, bool all, float x, const char *note,
                        const char *hints)
{
    float width = TOP_W - x - 8, start = floorf(6 - view->textY), top = SCREEN_H - 10 - HINT_H - (note ? NOTE_H : 0);
    for (const char *c = hints; *c; c++)
        top -= *c == '\n' ? HINT_H : 0;
    C2D_DrawRectSolid(x - 6, 0, 0.5f, TOP_W - x + 6, SCREEN_H, CLR_PANEL);
    float y = known ? drawProperties(view, backName, all, x, start, width)
                    : drawText("Face down", x, start, 0.62f, CLR_GOLD, width);
    view->textHidden = fmaxf(0, y - start + 6 - top);

    C2D_DrawRectSolid(x - 6, top, 0.5f, TOP_W - x + 6, SCREEN_H - top, CLR_PANEL);
    if (view->textHidden > 0) {
        float bar = top * top / (top + view->textHidden);
        C2D_DrawRectSolid(TOP_W - 3, (top - bar) * view->textY / view->textHidden, 0.5f, 3, bar, CLR_GOLD_DARK);
    }
    C2D_DrawRectSolid(x, top, 0.5f, width, 1, CLR_GOLD_DARK);
    if (note) {
        drawTextFit(note, x, top + 4 + NOTE_H / 2, 0.45f, CLR_ACCENT, width);
        top += NOTE_H;
    }
    drawText(hints, x, top + 5, 0.42f, CLR_GOLD_DARK, 0);
}

// Returns where its right edge is.
static float drawCard(const Game *game, u32 image)
{
    float scale = fminf(232 / game->cardWidth, 232 / game->cardHeight);
    float width = roundf(game->cardWidth * scale), height = roundf(game->cardHeight * scale);
    float y = floorf((SCREEN_H - height) / 2);
    if (!drawImage(image, IMAGE_ZOOM, 4, y, width, height) && !drawImage(image, IMAGE_THUMB, 4, y, width, height))
        C2D_DrawRectSolid(4, y, 0.5f, width, height, CLR_MAROON_DARK);
    return 4 + width;
}

void cardViewDraw(CardView *view, const char *hints)
{
    const char *backName;
    u32 image = sideImage(view, &backName);
    drawDetails(view, backName, true, true, drawCard(view->game, image) + 12, NULL, hints);
}

void cardViewDrawPlayed(CardView *view, bool known, u32 image, const char *note, const char *hints)
{
    drawDetails(view, NULL, known, false, drawCard(view->game, image) + 12, note, hints);
}
