// SPDX-License-Identifier: MIT

#include "ui.h"

#include "text.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define TAP_DISTANCE 6

#define WRAP_TEXT 2048

extern const u8 background_t3x[];
extern const u32 background_t3x_size;

static C2D_TextBuf s_text;
static C2D_SpriteSheet s_background;
static C2D_Font s_font; // NULL is the one that is always loaded
// Kept once loaded, as the GPU may still be drawing with them.
static C2D_Font s_fonts[CFG_REGION_TWN + 1]; // by region

bool uiInit(void)
{
    s_text = C2D_TextBufNew(8192);
    s_background = C2D_SpriteSheetLoadFromMem(background_t3x, background_t3x_size);
    return s_text && s_background;
}

void uiExit(void)
{
    if (s_text)
        C2D_TextBufDelete(s_text);
    if (s_background)
        C2D_SpriteSheetFree(s_background);
    for (int i = 0; i <= CFG_REGION_TWN; i++)
        C2D_FontFree(s_fonts[i]); // does nothing for NULL
}

static bool startsWith(const char *text, const char *start)
{
    return strncasecmp(text, start, strlen(start)) == 0;
}

// The region whose consoles have the font. All but three share one with Latin, Cyrillic and Japanese.
static u8 fontRegion(u8 region)
{
    return region == CFG_REGION_CHN || region == CFG_REGION_KOR || region == CFG_REGION_TWN ? region : CFG_REGION_USA;
}

bool uiSetLanguage(const char *code)
{
    u8 wanted = CFG_REGION_USA, console = CFG_REGION_USA;
    if (startsWith(code, "ko"))
        wanted = CFG_REGION_KOR;
    else if (startsWith(code, "zh-Hant") || startsWith(code, "zh-TW") || startsWith(code, "zh-HK"))
        wanted = CFG_REGION_TWN;
    else if (startsWith(code, "zh"))
        wanted = CFG_REGION_CHN;

    bool opened = R_SUCCEEDED(cfguInit()); // loading a font needs it too
    if (!opened || R_FAILED(CFGU_SecureInfoGetRegion(&console)))
        console = CFG_REGION_USA;
    C2D_Font *font = &s_fonts[wanted];
    // Every font has the letters of English.
    bool isLoaded = wanted == fontRegion(console) || startsWith(code, "en");
    if (!isLoaded && !*font)
        *font = C2D_FontLoadSystem(wanted);
    if (opened)
        cfguExit();
    if (!isLoaded && !*font)
        return false;
    s_font = isLoaded ? NULL : *font;
    return true;
}

void uiBeginFrame(void)
{
    C2D_TextBufClear(s_text);
}

void drawBackground(float width, float top, float height)
{
    C2D_Image image = C2D_SpriteSheetGetImage(s_background, 0);
    const Tex3DS_SubTexture *all = image.subtex;
    float u = (all->right - all->left) / all->width, v = (all->bottom - all->top) / all->height;
    float x = (all->width - width) / 2; // the middle
    Tex3DS_SubTexture part = {
        .width = width,
        .height = height,
        .left = all->left + u * x,
        .right = all->left + u * (x + width),
        .top = all->top + v * top,
        .bottom = all->top + v * (top + height),
    };
    image.subtex = &part;
    C2D_DrawImageAt(image, 0, top, 0.5f, NULL, 1, 1);
}

void drawButton(const char *text, float x, float y, float width, float height, bool focused)
{
    C2D_DrawRectSolid(x, y, 0.5f, width, height, focused ? CLR_ACCENT : CLR_GOLD_DARK);
    float edge = focused ? 2 : 1;
    C2D_DrawRectangle(x + edge, y + edge, 0.5f, width - 2 * edge, height - 2 * edge, CLR_MAROON, CLR_MAROON,
                      CLR_MAROON_DARK, CLR_MAROON_DARK);
    if (*text)
        drawTextCentered(text, x + width / 2, y + height / 2, 0.5f, CLR_TEXT);
}

void drawDisabledButton(const char *text, float x, float y, float width, float height)
{
    C2D_DrawRectSolid(x, y, 0.5f, width, height, CLR_GRAY);
    C2D_DrawRectSolid(x + 1, y + 1, 0.5f, width - 2, height - 2, CLR_GRAY_DARK);
    drawTextCentered(text, x + width / 2, y + height / 2, 0.5f, CLR_GRAY);
}

static void drawTitle(const char *title)
{
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, TITLE_H, CLR_PANEL);
    C2D_DrawRectSolid(0, TITLE_H - 1, 0.5f, BOTTOM_W, 1, CLR_GOLD_DARK);
    drawTextCentered(title, BOTTOM_W / 2, TITLE_H / 2, 0.55f, CLR_GOLD);
}

void drawTitleBar(const char *title)
{
    drawTitle(title);
    drawButton("B", BOTTOM_W - 34, 2, 32, TITLE_H - 5, false);
}

static void drawTrash(float x, float y)
{
    C2D_DrawRectSolid(x + 4, y, 0.5f, 5, 2, CLR_TEXT); // the handle
    C2D_DrawRectSolid(x, y + 2, 0.5f, 13, 2, CLR_TEXT);
    C2D_DrawRectSolid(x + 1, y + 5, 0.5f, 11, 10, CLR_TEXT);
    for (int i = 0; i < 3; i++)
        C2D_DrawRectSolid(x + 3 + i * 3, y + 7, 0.5f, 1, 6, CLR_MAROON_DARK);
}

void drawTitleBarDelete(const char *title, bool canDelete)
{
    drawTitle(title);
    drawButton("B", 2, 2, TITLE_BUTTON_W - 8, TITLE_H - 5, false);
    if (!canDelete)
        return;
    float x = BOTTOM_W - TITLE_BUTTON_W + 6;
    drawButton("", x, 2, TITLE_BUTTON_W - 8, TITLE_H - 5, false);
    drawTextCentered("R", x + 10, 2 + (TITLE_H - 5) / 2.0f, 0.5f, CLR_TEXT);
    drawTrash(x + 20, 5);
}

void drawBackButton(float x, float y, float width, float height)
{
    drawButton("", x, y, width, height, false);
    float left = x + width / 2 - 10, middle = y + height / 2;
    C2D_DrawTriangle(left, middle, CLR_TEXT, left + 9, middle - 7, CLR_TEXT, left + 9, middle + 7, CLR_TEXT, 0.5f);
    C2D_DrawRectSolid(left + 8, middle - 2, 0.5f, 11, 4, CLR_TEXT);
}

// The width of a character at size 1.
static float characterWidth(u32 character)
{
    const charWidthInfo_s *info = C2D_FontGetCharWidthInfo(s_font, C2D_FontGlyphIndexFromCodePoint(s_font, character));
    return info->charWidth * 30.0f / C2D_FontGetInfo(s_font)->tglp->cellHeight; // as citro2d scales it
}

float textWidth(const char *text, float size)
{
    float width = 0;
    for (u32 character; (character = textNext(&text));)
        width += characterWidth(character) * size;
    return width;
}

// Breaks lines at spaces, or inside words that are too long for a line.
static char *wrapText(const char *text, float size, float maxWidth)
{
    static char out[WRAP_TEXT];
    size_t length = 0, lineStart = 0, lastSpace = 0; // lastSpace is 0 if the line has none
    float width = 0, wordWidth = 0;                  // of the line, and of what follows its last space
    while (*text) {
        const char *start = text;
        u32 character = textNext(&text);
        size_t bytes = text - start;
        if (length + bytes + 2 > sizeof out)
            break;
        float advance = character == '\n' ? 0 : characterWidth(character) * size;
        // Chinese and Japanese lines can end anywhere.
        bool anywhere = (character >= 0x2E80 && character < 0xA000) || (character >= 0xFF00 && character < 0xFFF0);
        if (width + advance > maxWidth && length > lineStart && character != ' ') {
            if (lastSpace && !anywhere) {
                out[lastSpace] = '\n';
                lineStart = lastSpace + 1;
                width = wordWidth;
            } else {
                out[length++] = '\n';
                lineStart = length;
                width = 0;
            }
            lastSpace = 0;
        }
        if (character == ' ' && length > lineStart) {
            lastSpace = length;
            wordWidth = 0;
        } else {
            wordWidth += advance;
        }
        width += advance;
        memcpy(out + length, start, bytes);
        length += bytes;
        if (character == '\n') {
            lineStart = length;
            lastSpace = 0;
            width = wordWidth = 0;
        }
    }
    out[length] = '\0';
    return out;
}

float drawText(const char *text, float x, float y, float size, u32 color, float wrap)
{
    C2D_Text parsed;
    C2D_TextFontParse(&parsed, s_font, s_text, wrap > 0 ? wrapText(text, size, wrap) : text);
    C2D_TextOptimize(&parsed);
    float height;
    C2D_DrawText(&parsed, C2D_WithColor, x, y, 0.5f, size, size, color);
    C2D_TextGetDimensions(&parsed, size, size, NULL, &height);
    return y + height;
}

float drawProperty(const char *name, const char *value, float x, float y, float size, float wrap)
{
    static char line[WRAP_TEXT];
    snprintf(line, sizeof line, "%s: %s", name, value);
    char *text = wrapText(line, size, wrap - 1); // bold is a bit wider
    // Find the end of the name again, as wrapping may have added line breaks to it.
    size_t end = 0, length = strlen(name) + 1;
    for (size_t i = 0; i < length && text[end]; end++)
        if (text[end] == line[i] || line[i] == ' ')
            i++;
    bool sameLine = text[end] == ' ';
    value = text[end] ? text + end + 1 : "";
    text[end] = '\0';

    // The font has no bold, so draw it twice.
    drawText(text, x + 0.6f, y, size, CLR_GOLD, 0);
    float bottom = drawText(text, x, y, size, CLR_GOLD, 0);
    if (!*value)
        return bottom;
    if (!sameLine)
        return drawText(value, x, bottom, size, CLR_TEXT, 0);

    // The value starts next to the last line of the name, and its other lines are below.
    const char *last = strrchr(text, '\n');
    last = last ? last + 1 : text;
    char *rest = strchr(text + end + 1, '\n');
    if (rest)
        *rest++ = '\0';
    int lines = 1;
    for (const char *c = text; *c; c++)
        lines += *c == '\n';
    drawText(value, x + textWidth(last, size) + textWidth(" ", size) + 1, bottom - (bottom - y) / lines, size, CLR_TEXT, 0);
    return rest && *rest ? drawText(rest, x, bottom, size, CLR_TEXT, 0) : bottom;
}

void drawTextFit(const char *text, float x, float centerY, float size, u32 color, float maxWidth)
{
    char cut[256];
    if (textWidth(text, size) > maxWidth || strlen(text) >= sizeof cut) {
        const char *end = text;
        float width = textWidth("...", size);
        while (*end && end - text < (int)sizeof cut - 8) {
            const char *next = end;
            width += characterWidth(textNext(&next)) * size;
            if (width > maxWidth)
                break;
            end = next;
        }
        snprintf(cut, sizeof cut, "%.*s...", (int)(end - text), text);
        text = cut;
    }
    C2D_Text parsed;
    float height;
    C2D_TextFontParse(&parsed, s_font, s_text, text);
    C2D_TextOptimize(&parsed);
    C2D_TextGetDimensions(&parsed, size, size, NULL, &height);
    C2D_DrawText(&parsed, C2D_WithColor, x, roundf(centerY - height / 2), 0.5f, size, size, color);
}

void drawTextCentered(const char *text, float centerX, float centerY, float size, u32 color)
{
    C2D_Text parsed;
    float width, height;
    C2D_TextFontParse(&parsed, s_font, s_text, text);
    C2D_TextOptimize(&parsed);
    C2D_TextGetDimensions(&parsed, size, size, &width, &height);
    C2D_DrawText(&parsed, C2D_WithColor, roundf(centerX - width / 2), roundf(centerY - height / 2), 0.5f, size, size,
                 color);
}

void drawTextRight(const char *text, float right, float centerY, float size, u32 color)
{
    C2D_Text parsed;
    float width, height;
    C2D_TextFontParse(&parsed, s_font, s_text, text);
    C2D_TextOptimize(&parsed);
    C2D_TextGetDimensions(&parsed, size, size, &width, &height);
    C2D_DrawText(&parsed, C2D_WithColor, roundf(right - width), roundf(centerY - height / 2), 0.5f, size, size, color);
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

bool drawImageFit(u32 image, ImageKind kind, float width, float height)
{
    C2D_Image loaded;
    if (!imageGet(image, kind, &loaded))
        return false;
    float scale = fminf(width / loaded.subtex->width, height / loaded.subtex->height);
    float w = roundf(loaded.subtex->width * scale), h = roundf(loaded.subtex->height * scale);
    return drawImage(image, kind, floorf((width - w) / 2), floorf((height - h) / 2), w, h);
}

void drawCardDetails(const Game *game, const PackCard *card, float x, float bottom)
{
    const Pack *pack = &game->pack;
    float width = TOP_W - x - 6;
    float y = drawText(packCardName(pack, card), x, 8, 0.65f, CLR_TEXT, width);
    y = drawText(packSetName(pack, card->set), x, y + 2, 0.42f, CLR_DIM, width) + 6;
    for (u32 i = 0; i < game->propertyCount && y < bottom; i++) {
        const char *value = packPropertyText(pack, card, i);
        if (!*value)
            continue;
        y = drawProperty(game->properties[i].display, value, x, y, 0.48f, width) + 1;
    }
}

bool scrollTouch(Scroll *scroll, const Input *input, float maximum)
{
    bool tapped = false;
    if (input->down & KEY_TOUCH) {
        scroll->touching = true;
        scroll->dragging = false;
        scroll->velocity = 0;
        scroll->startX = input->touch.px;
        scroll->startY = scroll->lastY = input->touch.py;
    } else if (scroll->touching && (input->held & KEY_TOUCH)) {
        int y = input->touch.py;
        if (abs(y - scroll->startY) > TAP_DISTANCE)
            scroll->dragging = true;
        if (scroll->dragging) {
            float moved = scroll->lastY - y;
            scroll->position += moved;
            scroll->velocity = scroll->velocity * 0.5f + moved * 0.5f;
            scroll->lastY = y;
        }
    } else if (scroll->touching) {
        scroll->touching = false;
        tapped = !scroll->dragging;
    } else {
        scroll->position += scroll->velocity;
        scroll->velocity *= 0.95f;
        if (fabsf(scroll->velocity) < 0.2f)
            scroll->velocity = 0;
    }

    if (maximum < 0)
        maximum = 0;
    if (scroll->position < 0 || scroll->position > maximum) {
        scroll->position = scroll->position < 0 ? 0 : maximum;
        scroll->velocity = 0;
    }
    return tapped;
}

void scrollShow(Scroll *scroll, float top, float height, float viewHeight)
{
    scroll->velocity = 0;
    if (scroll->position > top)
        scroll->position = top;
    if (scroll->position < top + height - viewHeight)
        scroll->position = top + height - viewHeight;
}

void drawQuestion(const char *text, const char *note)
{
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, C2D_Color32(0, 0, 0, 0xA0));
    C2D_DrawRectSolid(30, 74, 0.5f, 260, 92, CLR_GOLD_DARK);
    C2D_DrawRectSolid(31, 75, 0.5f, 258, 90, CLR_PANEL);
    drawTextCentered(text, BOTTOM_W / 2, note ? 90 : 98, fminf(0.55f, 246 / textWidth(text, 1)), CLR_TEXT);
    if (note)
        drawTextCentered(note, BOTTOM_W / 2, 109, 0.45f, CLR_GOLD_DARK);
    drawButton("B: No", 40, 124, 116, 32, false);
    drawButton("A: Yes", 164, 124, 116, 32, false);
}

Answer questionUpdate(const Input *input)
{
    static bool touching;
    static int x, y;
    if (input->down & KEY_TOUCH) {
        touching = true;
        x = input->touch.px;
        y = input->touch.py;
    }
    bool tapped = touching && !(input->held & KEY_TOUCH);
    if (tapped)
        touching = false;
    bool onButtons = tapped && y >= 124 && y < 156;
    if ((input->down & KEY_B) || (onButtons && x >= 40 && x < 156))
        return ANSWER_NO;
    if ((input->down & KEY_A) || (onButtons && x >= 164 && x < 280))
        return ANSWER_YES;
    return ANSWER_NONE;
}
