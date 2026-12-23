// SPDX-License-Identifier: MIT
//
// Receives .cia builds over Wi-Fi and saves them to the SD card root, so they
// can be installed from DevMenu without removing the card. It speaks just
// enough HTTP for `curl -T file.cia http://<ip>:8000/`. It never installs or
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
#include <unistd.h>

#define PORT 8000
#define SOC_ALIGN 0x1000
#define SOC_SIZE 0x100000
#define HEADER_MAX 2048
#define NAME_MAX_LEN 64
#define CHUNK 0x8000
#define IDLE_TIMEOUT_MS 10000
#define TMP_PATH "sdmc:/cgs-receiver.part"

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
// timeout or cancel.
static int recvSome(int fd, void *buf, size_t len)
{
    u64 start = osGetTime();
    for (;;) {
        int n = recv(fd, buf, len, 0);
        if (n >= 0)
            return n;
        if (errno != EAGAIN && errno != EWOULDBLOCK)
            return -1;
        if (osGetTime() - start > IDLE_TIMEOUT_MS || !pump())
            return -1;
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

// Accepts only a plain "<name>.cia", so a request can neither leave the SD
// root nor replace other kinds of files.
static bool validName(const char *name)
{
    size_t len = strlen(name);
    if (len < 5 || len > NAME_MAX_LEN || name[0] == '.' || strcasecmp(name + len - 4, ".cia") != 0)
        return false;
    for (; *name; name++)
        if (!isalnum((unsigned char)*name) && !strchr("._-", *name))
            return false;
    return true;
}

static bool receiveBody(int fd, FILE *file, const u8 *early, u32 earlyLen, u32 size)
{
    if (earlyLen > size)
        earlyLen = size;
    if (fwrite(early, 1, earlyLen, file) != earlyLen)
        return false;

    u32 done = earlyLen;
    int shown = -1;
    while (done < size) {
        u32 want = size - done < CHUNK ? size - done : CHUNK;
        int n = recvSome(fd, s_chunk, want);
        if (n <= 0 || fwrite(s_chunk, 1, n, file) != (size_t)n)
            return false;
        done += n;
        int percent = (int)((u64)done * 100 / size);
        if (percent != shown) {
            shown = percent;
            printf("\r%3d%%  %lu / %lu KB", percent, done / 1024, size / 1024);
        }
    }
    printf("\n");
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
    if (sscanf(s_header, "PUT /%65[^ /?] HTTP/", name) != 1 || !validName(name)) {
        reply(fd, "400 Bad Request", "Use: curl -T <name>.cia http://<ip>:8000/");
        return;
    }
    const char *lengthText = headerValue(s_header, "Content-Length");
    u32 size = lengthText ? strtoul(lengthText, NULL, 10) : 0;
    if (size == 0) {
        reply(fd, "411 Length Required", "Content-Length required");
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
    bool ok = receiveBody(fd, file, early, earlyLen, size);
    ok = fclose(file) == 0 && ok;

    // Replace the old build only once the new one is complete.
    char path[NAME_MAX_LEN + 16];
    snprintf(path, sizeof path, "sdmc:/%s", name);
    if (ok) {
        remove(path);
        ok = rename(TMP_PATH, path) == 0;
    }
    if (!ok) {
        remove(TMP_PATH);
        reply(fd, "500 Internal Server Error", "Transfer failed");
        return;
    }
    reply(fd, "201 Created", "Saved. Press START, then install it from SDMC.");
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
        handleClient(client);
        shutdown(client, SHUT_RDWR);
        close(client);
    }

    if (listener >= 0)
        close(listener);
    socExit();
    free(socBuffer);
}

int main(void)
{
    gfxInitDefault();
    consoleInit(GFX_TOP, NULL);
    printf("CGS Receiver\n\n");
    acInit();
    serve();
    acExit();
    gfxExit();
    return 0;
}
