// SPDX-License-Identifier: MIT

#include "triggers.h"

#include <malloc.h>
#include <stdlib.h>
#include <string.h>

// The memory shared with the service: 16 bytes of status, 16 about the received packets, those packets (first
// the offset and size of each, then a ring with their bytes), and the same again for what is sent.
#define SHARED_SIZE 0x1000
#define RECEIVED 0x20 // where the received packets are
#define RECEIVED_SIZE 0x400
#define RECEIVED_COUNT 32
#define RING_SIZE (RECEIVED_SIZE - RECEIVED_COUNT * 8)
#define SENT_SIZE 0x200
#define SENT_COUNT 16
#define BIT_RATE 4 // 115200

#define CIRCLE_PAD_PRO 1
#define CONNECTED 2
#define INTERVAL 10        // in ms, between packets
#define RETRY_FRAMES 60    // before connecting again
#define SILENT_FRAMES 30   // without packets, until the buttons count as released
#define STATE_PACKET 0x10  // the first byte of the packets with the buttons
#define STATE_LENGTH 6

static Handle s_service, s_memory;
static u8 *s_shared;
static bool s_polling; // the buttons were asked for since it is connected
static int s_wait, s_silence;
static u32 s_held;

static Result callService(u32 *command)
{
    Result result = svcSendSyncRequest(s_service);
    return R_FAILED(result) ? result : (Result)command[1];
}

static Result startService(void)
{
    u32 *command = getThreadCommandBuffer();
    command[0] = IPC_MakeHeader(0x18, 6, 2);
    command[1] = SHARED_SIZE;
    command[2] = RECEIVED_SIZE;
    command[3] = RECEIVED_COUNT;
    command[4] = SENT_SIZE;
    command[5] = SENT_COUNT;
    command[6] = BIT_RATE;
    command[7] = IPC_Desc_SharedHandles(1);
    command[8] = s_memory;
    return callService(command);
}

static Result stopService(void)
{
    u32 *command = getThreadCommandBuffer();
    command[0] = IPC_MakeHeader(0x2, 0, 0);
    return callService(command);
}

static Result connectPad(void)
{
    u32 *command = getThreadCommandBuffer();
    command[0] = IPC_MakeHeader(0x6, 1, 0);
    command[1] = CIRCLE_PAD_PRO;
    return callService(command);
}

static Result disconnectPad(void)
{
    u32 *command = getThreadCommandBuffer();
    command[0] = IPC_MakeHeader(0x9, 0, 0);
    return callService(command);
}

static Result askForButtons(void)
{
    static const u8 request[] = {1, INTERVAL, (INTERVAL + 2) << 2};
    u32 *command = getThreadCommandBuffer();
    command[0] = IPC_MakeHeader(0xD, 1, 2);
    command[1] = sizeof request;
    command[2] = IPC_Desc_StaticBuffer(sizeof request, 0);
    command[3] = (u32)request;
    return callService(command);
}

static Result release(u32 count)
{
    u32 *command = getThreadCommandBuffer();
    command[0] = IPC_MakeHeader(0x19, 1, 0);
    command[1] = count;
    return callService(command);
}

static u32 sharedWord(u32 offset)
{
    return *(volatile u32 *)(s_shared + offset);
}

// Reads the buttons if it is a whole packet with them.
static bool readPacket(u32 index)
{
    u8 packet[3 + STATE_LENGTH + 1]; // start, network, length, content, checksum
    u32 offset = sharedWord(RECEIVED + index * 8), size = sharedWord(RECEIVED + index * 8 + 4);
    if (size != sizeof packet)
        return false;
    u8 checksum = 0; // CRC-8, which is 0 over all with the checksum
    for (u32 i = 0; i < size; i++) {
        packet[i] = s_shared[RECEIVED + RECEIVED_COUNT * 8 + (offset + i) % RING_SIZE];
        checksum ^= packet[i];
        for (int bit = 0; bit < 8; bit++)
            checksum = checksum & 0x80 ? checksum << 1 ^ 0x07 : checksum << 1;
    }
    if (packet[0] != 0xA5 || packet[2] != STATE_LENGTH || packet[3] != STATE_PACKET || checksum != 0)
        return false;
    u8 released = packet[3 + 4];
    s_held = (released & BIT(5) ? 0 : KEY_ZL) | (released & BIT(6) ? 0 : KEY_ZR);
    return true;
}

void triggersInit(void)
{
    bool isNew = false;
    if (irrstSharedMem || R_FAILED(APT_CheckNew3DS(&isNew)) || !isNew)
        return;
    if (R_FAILED(srvGetServiceHandle(&s_service, "ir:USER")))
        return;
    s_shared = memalign(0x1000, SHARED_SIZE);
    if (s_shared) {
        memset(s_shared, 0, SHARED_SIZE);
        if (R_SUCCEEDED(svcCreateMemoryBlock(&s_memory, (u32)s_shared, SHARED_SIZE, MEMPERM_READ, MEMPERM_READWRITE))) {
            if (R_SUCCEEDED(startService()))
                return;
            svcCloseHandle(s_memory);
        }
        free(s_shared);
        s_shared = NULL;
    }
    svcCloseHandle(s_service);
}

void triggersExit(void)
{
    if (!s_shared)
        return;
    disconnectPad();
    stopService();
    svcCloseHandle(s_memory);
    svcCloseHandle(s_service);
    free(s_shared);
    s_shared = NULL;
}

u32 triggersHeld(void)
{
    if (!s_shared)
        return 0;
    if (s_wait > 0)
        s_wait--;
    if (s_shared[8] != CONNECTED) { // also after the console slept
        s_polling = false;
        s_held = 0;
        if (s_wait == 0) {
            connectPad();
            s_wait = RETRY_FRAMES;
        }
        if (s_shared[8] != CONNECTED)
            return 0;
        s_wait = 0;
    }
    if (!s_polling && s_wait == 0) {
        s_polling = R_SUCCEEDED(askForButtons());
        s_wait = RETRY_FRAMES;
        s_silence = 0;
    }

    u32 first = sharedWord(0x10), count = sharedWord(0x18);
    bool read = false;
    if (count > 0 && count <= RECEIVED_COUNT) {
        for (u32 i = count; i > 0 && !read; i--) // only the latest one matters
            read = readPacket((first + i - 1) % RECEIVED_COUNT);
        release(count);
    }
    s_silence = read ? 0 : s_silence + 1;
    if (s_silence >= SILENT_FRAMES) {
        s_held = 0;
        s_polling = false; // ask again
    }
    return s_held;
}
