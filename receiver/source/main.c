// SPDX-License-Identifier: MIT
//
// Receives files over Wi-Fi, so the SD card can stay in the console: .cia builds
// go to the SD card root, to be installed from DevMenu, and .cgspack game packs
// to the app's folder. It speaks just enough HTTP for `curl -T file.cia http://<ip>:8000/`. It never installs or
// runs what it receives.

#include <3ds.h>

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define PORT 8000
#define SOC_ALIGN 0x1000
#define SOC_SIZE 0x100000
#define HEADER_MAX 2048
#define NAME_MAX_LEN 64
#define CHUNK 0x10000
#define RECV_BUFFER 0x8000
#define UI_INTERVAL_MS 100
#define IDLE_TIMEOUT_MS 10000
#define TMP_PATH "sdmc:/cgs-receiver.part"
#define OLD_PATH "sdmc:/cgs-receiver.old"
#define PACK_DIR "sdmc:/cgs-3ds"

static char s_header[HEADER_MAX + 1];
static u8 s_chunk[CHUNK];

// One frame of housekeeping. Returns false when the user or system wants out.
static bool pump(void)
{
    if (!aptMainLoop())
        return false;
    hidScanInput();
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
    return !(hidKeysHeld() & (KEY_START | KEY_B));
}

static void setNonBlocking(int fd)
{
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
}

// Like recv(), but keeps the UI alive. Returns 0 on close, -1 on error,
// timeout or cancel. pump() waits for the next frame, so it runs only every
// UI_INTERVAL_MS; calling it whenever no data is ready would throttle transfers.
static int recvSome(int fd, void *buf, size_t len)
{
    static u64 lastPump;
    u64 start = osGetTime();
    for (;;) {
        u64 now = osGetTime();
        if (now - start > IDLE_TIMEOUT_MS)
            return -1;
        if (now - lastPump >= UI_INTERVAL_MS) {
            lastPump = now;
            if (!pump())
                return -1;
        }
        int n = recv(fd, buf, len, 0);
        if (n >= 0)
            return n;
        if (errno != EAGAIN && errno != EWOULDBLOCK)
            return -1;
        svcSleepThread(1000000); // 1 ms
    }
}

static void sendAll(int fd, const char *text)
{
    size_t left = strlen(text);
    u64 start = osGetTime();
    while (left > 0) {
        int n = send(fd, text, left, 0);
        if (n > 0) {
            text += n;
            left -= n;
        } else if ((errno != EAGAIN && errno != EWOULDBLOCK) ||
                   osGetTime() - start > IDLE_TIMEOUT_MS || !pump()) {
            return;
        }
    }
}

static void reply(int fd, const char *status, const char *message)
{
    char out[256];
    snprintf(out, sizeof out,
             "HTTP/1.1 %s\r\nContent-Length: %u\r\nConnection: close\r\n\r\n%s\n",
             status, (unsigned)strlen(message) + 1, message);
    sendAll(fd, out);
    printf("%s\n", message);
}

// Finds a header's value, ignoring case. Returns NULL when absent.
static const char *headerValue(const char *header, const char *name)
{
    size_t len = strlen(name);
    for (const char *line = strstr(header, "\r\n"); line; line = strstr(line, "\r\n")) {
        line += 2;
        if (strncasecmp(line, name, len) == 0 && line[len] == ':') {
            line += len + 1;
            while (*line == ' ')
                line++;
            return line;
        }
    }
    return NULL;
}

static bool hasExtension(const char *name, const char *extension)
{
    size_t len = strlen(name), extensionLen = strlen(extension);
    return len > extensionLen && strcasecmp(name + len - extensionLen, extension) == 0;
}

// Accepts only a plain "<name>.cia" or "<name>.cgspack", so a request can
// neither choose a folder nor replace other kinds of files.
static bool validName(const char *name)
{
    if (strlen(name) > NAME_MAX_LEN || name[0] == '.' ||
        (!hasExtension(name, ".cia") && !hasExtension(name, ".cgspack")))
        return false;
    for (; *name; name++)
        if (!isalnum((unsigned char)*name) && !strchr("._-", *name))
            return false;
    return true;
}

// Writes the SD card in whole chunks, since small writes are slow. Adds the
// time spent writing to *sdMs.
static bool receiveBody(int fd, FILE *file, const u8 *early, u32 earlyLen, u32 size, u32 *sdMs)
{
    u32 fill = earlyLen < size ? earlyLen : size;
    memcpy(s_chunk, early, fill); // HEADER_MAX < CHUNK
    u32 done = fill;
    int shown = -1;
    for (;;) {
        if (fill == CHUNK || done == size) {
            u64 start = osGetTime();
            if (fwrite(s_chunk, 1, fill, file) != fill)
                return false;
            *sdMs += osGetTime() - start;
            fill = 0;
        }
        int percent = (int)((u64)done * 100 / size);
        if (percent != shown) {
            shown = percent;
            printf("\r%3d%%  %lu / %lu KB", percent, done / 1024, size / 1024);
        }
        if (done == size)
            break;
        u32 room = CHUNK - fill;
        int n = recvSome(fd, s_chunk + fill, size - done < room ? size - done : room);
        if (n <= 0)
            return false;
        fill += n;
        done += n;
    }
    printf("\n");
    return true;
}

// Copies the file name out of "PUT /<name> HTTP/...".
static bool parseTarget(const char *header, char *name, size_t size)
{
    static const char method[] = "PUT /";
    if (strncmp(header, method, sizeof method - 1) != 0)
        return false;
    const char *start = header + sizeof method - 1;
    size_t len = strcspn(start, " \r\n");
    if (len >= size || strncmp(start + len, " HTTP/", 6) != 0)
        return false;
    memcpy(name, start, len);
    name[len] = '\0';
    return validName(name);
}

// Returns 0 unless the text up to the line's end is a number that fits.
static u32 parseLength(const char *text)
{
    u64 value = 0;
    const char *c = text;
    for (; isdigit((unsigned char)*c); c++) {
        value = value * 10 + (*c - '0');
        if (value > UINT32_MAX)
            return 0;
    }
    while (*c == ' ' || *c == '\t')
        c++;
    return c != text && *c == '\r' ? value : 0;
}

// Moves the received file to its place. If that fails, the old file is put
// back; if even that fails, it is left at OLD_PATH.
static bool replaceFile(const char *path)
{
    remove(OLD_PATH);
    bool hadOld = rename(path, OLD_PATH) == 0;
    if (rename(TMP_PATH, path) != 0) {
        if (hadOld)
            rename(OLD_PATH, path);
        return false;
    }
    if (hadOld)
        remove(OLD_PATH);
    return true;
}

static void handleClient(int fd)
{
    int used = 0;
    char *end = NULL;
    while (!end) {
        if (used == HEADER_MAX) {
            reply(fd, "431 Request Header Fields Too Large", "Request header too large");
            return;
        }
        int n = recvSome(fd, s_header + used, HEADER_MAX - used);
        if (n <= 0)
            return;
        used += n;
        s_header[used] = '\0';
        end = strstr(s_header, "\r\n\r\n");
    }
    end[2] = '\0'; // keep the last header's line ending
    const u8 *early = (const u8 *)end + 4;
    u32 earlyLen = used - (early - (const u8 *)s_header);

    char name[NAME_MAX_LEN + 2];
    if (!parseTarget(s_header, name, sizeof name)) {
        reply(fd, "400 Bad Request", "Use: curl -T <name>.cia or <name>.cgspack http://<ip>:8000/");
        return;
    }
    const char *lengthText = headerValue(s_header, "Content-Length");
    u32 size = lengthText ? parseLength(lengthText) : 0;
    if (size == 0) {
        reply(fd, "411 Length Required", "A valid Content-Length is required");
        return;
    }
    if (headerValue(s_header, "Expect"))
        sendAll(fd, "HTTP/1.1 100 Continue\r\n\r\n");

    printf("\nReceiving %s\n", name);
    FILE *file = fopen(TMP_PATH, "wb");
    if (!file) {
        reply(fd, "500 Internal Server Error", "Cannot write to the SD card");
        return;
    }
    setvbuf(file, NULL, _IONBF, 0); // receiveBody() already batches writes
    u64 start = osGetTime();
    u32 sdMs = 0;
    bool ok = receiveBody(fd, file, early, earlyLen, size, &sdMs);
    u32 totalMs = osGetTime() - start;
    ok = fclose(file) == 0 && ok;

    // Replace the old build only once the new one is complete.
    char path[NAME_MAX_LEN + 32];
    bool isPack = hasExtension(name, ".cgspack");
    if (isPack)
        mkdir(PACK_DIR, 0777);
    snprintf(path, sizeof path, "%s/%s", isPack ? PACK_DIR : "sdmc:", name);
    if (ok)
        ok = replaceFile(path);
    if (!ok) {
        remove(TMP_PATH);
        reply(fd, "500 Internal Server Error", "Transfer failed");
        return;
    }
    char saved[128];
    snprintf(saved, sizeof saved,
             "Saved %lu KB in %lu ms (SD card %lu ms).\n%s", size / 1024, totalMs, sdMs,
             isPack ? "Open Card Game Simulator to use it." : "Press START, then install it from SDMC.");
    reply(fd, "201 Created", saved);
}

static int openListener(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PORT);
    addr.sin_addr.s_addr = gethostid();
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(fd, 1) != 0) {
        close(fd);
        return -1;
    }
    setNonBlocking(fd);
    return fd;
}

// DevMenu may not bring Wi-Fi up by itself, so ask for a connection.
static Result connectWifi(void)
{
    u32 status = 0;
    Result rc = ACU_GetWifiStatus(&status);
    if (R_SUCCEEDED(rc) && status != 0)
        return 0;

    acuConfig config;
    Handle event;
    rc = ACU_CreateDefaultConfig(&config);
    if (R_FAILED(rc))
        return rc;
    rc = svcCreateEvent(&event, RESET_ONESHOT);
    if (R_FAILED(rc))
        return rc;
    rc = ACU_ConnectAsync(&config, event);
    if (R_SUCCEEDED(rc)) {
        u64 start = osGetTime();
        while (svcWaitSynchronization(event, 0) != 0 && osGetTime() - start < 30000 && pump())
            ;
        rc = ACU_GetWifiStatus(&status);
        if (R_SUCCEEDED(rc) && status == 0)
            rc = -1;
    }
    svcCloseHandle(event);
    return rc;
}

static void serve(void)
{
    printf("Connecting to Wi-Fi...\n");
    Result rc = connectWifi();
    if (R_FAILED(rc))
        printf("Wi-Fi connection failed: %08lX\n", rc);

    u32 *socBuffer = memalign(SOC_ALIGN, SOC_SIZE);
    rc = socBuffer ? socInit(socBuffer, SOC_SIZE) : -1;
    if (R_FAILED(rc)) {
        printf("Network start failed: %08lX\n", rc);
        printf("Set up Wi-Fi on the console, then retry.\n\nSTART: exit\n");
        while (pump())
            ;
        free(socBuffer);
        return;
    }

    int listener = openListener();
    if (listener < 0) {
        printf("Cannot listen on port %d (errno %d)\n\nSTART: exit\n", PORT, errno);
    } else {
        struct in_addr ip = {.s_addr = gethostid()};
        printf("\nReady. On the PC, run:\n\n  make send IP=%s\n\nSTART: exit   B: cancel/exit\n",
               inet_ntoa(ip));
    }
    while (pump()) {
        int client = listener < 0 ? -1 : accept(listener, NULL, NULL);
        if (client < 0)
            continue;
        setNonBlocking(client);
        int window = RECV_BUFFER;
        setsockopt(client, SOL_SOCKET, SO_RCVBUF, &window, sizeof window);
        handleClient(client);
        shutdown(client, SHUT_RDWR);
        close(client);
    }

    if (listener >= 0)
        close(listener);
    socExit();
    free(socBuffer);
}

// Reports SD access up front, before a transfer depends on it.
static void checkSd(void)
{
    FS_Archive sd;
    Result rc = FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    if (R_FAILED(rc)) {
        printf("SD card: cannot open (%08lX)\n", rc);
        return;
    }
    FS_Path path = fsMakePath(PATH_ASCII, "/cgs-receiver.part");
    FSUSER_DeleteFile(sd, path);
    rc = FSUSER_CreateFile(sd, path, 0, 16);
    FSUSER_DeleteFile(sd, path);
    FSUSER_CloseArchive(sd);
    if (R_FAILED(rc))
        printf("SD card: cannot write (%08lX)\n", rc);
    else
        printf("SD card: OK\n");
}

int main(void)
{
    osSetSpeedupEnable(true); // no effect on original models
    gfxInitDefault();
    consoleInit(GFX_TOP, NULL);
    printf("CGS Receiver\n\n");
    checkSd();
    acInit();
    serve();
    acExit();
    gfxExit();
    return 0;
}
