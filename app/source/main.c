// SPDX-License-Identifier: MIT
//
// cgs-3ds hello world: proves the toolchain, citro2d on both screens, input
// and touch. Runs in Azahar and on hardware via the Homebrew Launcher.

#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>

#define TOP_W 400
#define BOTTOM_W 320
#define SCREEN_H 240

// Poker-card aspect ratio (2.5 x 3.5), the CGS default card size.
#define CARD_W 100.0f
#define CARD_H 140.0f

static void drawCard(float x, float y, bool faceUp, u32 face, u32 back, u32 border)
{
    C2D_DrawRectSolid(x - 2, y - 2, 0.5f, CARD_W + 4, CARD_H + 4, border);
    C2D_DrawRectSolid(x, y, 0.5f, CARD_W, CARD_H, faceUp ? face : back);
}

int main(void)
{
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    osSetSpeedupEnable(true); // New 3DS/2DS: 804 MHz + L2 cache

    C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget *bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    C2D_TextBuf staticBuf = C2D_TextBufNew(256);
    C2D_TextBuf dynamicBuf = C2D_TextBufNew(256);
    C2D_Text title, hint;
    C2D_TextParse(&title, staticBuf, "Card Game Simulator");
    C2D_TextParse(&hint, staticBuf, "A: flip card   Touch: move card   START: exit");
    C2D_TextOptimize(&title);
    C2D_TextOptimize(&hint);

    const u32 clrTable = C2D_Color32(0x1B, 0x5E, 0x20, 0xFF);
    const u32 clrFace = C2D_Color32(0xFA, 0xFA, 0xFA, 0xFF);
    const u32 clrBack = C2D_Color32(0x8E, 0x24, 0x2A, 0xFF);
    const u32 clrBorder = C2D_Color32(0x20, 0x20, 0x20, 0xFF);
    const u32 clrText = C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF);

    bool faceUp = true;
    float cardX = (BOTTOM_W - CARD_W) / 2, cardY = (SCREEN_H - CARD_H) / 2;

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_START)
            break;
        if (down & KEY_A)
            faceUp = !faceUp;

        touchPosition touch;
        bool touching = hidKeysHeld() & KEY_TOUCH;
        if (touching) {
            hidTouchRead(&touch);
            cardX = touch.px - CARD_W / 2;
            cardY = touch.py - CARD_H / 2;
        }

        char status[64];
        if (touching)
            snprintf(status, sizeof status, "touch %3d,%3d", touch.px, touch.py);
        else
            snprintf(status, sizeof status, "card %s", faceUp ? "face up" : "face down");
        C2D_TextBufClear(dynamicBuf);
        C2D_Text statusText;
        C2D_TextParse(&statusText, dynamicBuf, status);
        C2D_TextOptimize(&statusText);

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

        // Top screen: zoomed view of the card.
        C2D_TargetClear(top, clrTable);
        C2D_SceneBegin(top);
        C2D_DrawText(&title, C2D_WithColor | C2D_AlignCenter, TOP_W / 2.0f, 8, 0.5f, 0.8f, 0.8f, clrText);
        C2D_DrawText(&statusText, C2D_WithColor | C2D_AlignCenter, TOP_W / 2.0f, 212, 0.5f, 0.5f, 0.5f, clrText);
        drawCard((TOP_W - CARD_W * 1.2f) / 2 + 10, 45, faceUp, clrFace, clrBack, clrBorder);

        // Bottom screen: the table, with a card that follows the stylus.
        C2D_TargetClear(bottom, clrTable);
        C2D_SceneBegin(bottom);
        drawCard(cardX, cardY, faceUp, clrFace, clrBack, clrBorder);
        C2D_DrawText(&hint, C2D_WithColor | C2D_AlignCenter, BOTTOM_W / 2.0f, 222, 0.5f, 0.42f, 0.42f, clrText);

        C3D_FrameEnd(0);
    }

    C2D_TextBufDelete(dynamicBuf);
    C2D_TextBufDelete(staticBuf);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
