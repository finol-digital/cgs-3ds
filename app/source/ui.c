// SPDX-License-Identifier: MIT

#include "ui.h"

#include <math.h>

static C2D_TextBuf s_text;

bool uiInit(void)
{
    s_text = C2D_TextBufNew(4096);
    return s_text != NULL;
}

void uiExit(void)
{
    if (s_text)
        C2D_TextBufDelete(s_text);
}

void uiBeginFrame(void)
{
    C2D_TextBufClear(s_text);
}

float drawText(const char *text, float x, float y, float size, u32 color, float wrap)
{
    C2D_Text parsed;
    C2D_TextParse(&parsed, s_text, text);
    C2D_TextOptimize(&parsed);
    float height;
    if (wrap > 0) {
        C2D_DrawText(&parsed, C2D_WithColor | C2D_WordWrap, x, y, 0.5f, size, size, color, wrap);
        // Lines after wrapping are not reported, so estimate them from the unwrapped width.
        float width;
        C2D_TextGetDimensions(&parsed, size, size, &width, &height);
        height *= ceilf(width * 1.1f / wrap);
    } else {
        C2D_DrawText(&parsed, C2D_WithColor, x, y, 0.5f, size, size, color);
        C2D_TextGetDimensions(&parsed, size, size, NULL, &height);
    }
    return y + height;
}

bool drawImage(u32 image, ImageKind kind, float x, float y, float width, float height)
{
    return drawImageRotated(image, kind, x + width / 2, y + height / 2, width, height, 0);
}

bool drawImageRotated(u32 image, ImageKind kind, float centerX, float centerY, float width, float height,
                      float degrees)
{
    C2D_Image loaded;
    if (!imageGet(image, kind, &loaded))
        return false;
    C2D_DrawImageAtRotated(loaded, centerX, centerY, 0.5f, C3D_AngleFromDegrees(degrees), NULL,
                           width / loaded.subtex->width, height / loaded.subtex->height);
    return true;
}

void drawCardDetails(const Game *game, const PackCard *card, float x, float bottom)
{
    const Pack *pack = &game->pack;
    float width = TOP_W - x - 6;
    float y = drawText(packString(pack, card->name), x, 8, 0.65f, CLR_TEXT, width);
    y = drawText(packString(pack, pack->sets[card->set].name), x, y + 2, 0.42f, CLR_DIM, width) + 6;
    for (u32 i = 0; i < game->propertyCount && y < bottom; i++) {
        const char *value = packProperty(pack, card, i);
        if (!*value)
            continue;
        y = drawText(game->properties[i], x, y, 0.4f, CLR_DIM, 0);
        y = drawText(value, x, y - 2, 0.5f, CLR_TEXT, width) + 2;
    }
}
