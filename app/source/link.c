// SPDX-License-Identifier: MIT

#include "link.h"

#include "text.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define CHUNK 4096
#define MAX_WAITING (512 << 10) // bytes to send to someone who does not receive them
#define SOCKET_BUFFER 0x8000

uint32_t linkTime(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    return (uint32_t)((uint64_t)now.tv_sec * 1000 + now.tv_usec / 1000);
}

// --- Buffers ---

// Makes room at the end for more bytes.
static bool reserve(LinkBuffer *buffer, size_t bytes)
{
    if (buffer->capacity - buffer->end >= bytes)
        return true;
    if (buffer->start > 0) {
        buffer->end -= buffer->start;
        memmove(buffer->data, buffer->data + buffer->start, buffer->end);
        buffer->start = 0;
    }
    if (buffer->capacity - buffer->end >= bytes)
        return true;
    size_t capacity = buffer->capacity ? buffer->capacity : CHUNK;
    while (capacity - buffer->end < bytes)
        capacity *= 2;
    uint8_t *data = realloc(buffer->data, capacity);
    if (!data)
        return false;
    buffer->data = data;
    buffer->capacity = capacity;
    return true;
}

static bool append(LinkBuffer *buffer, const uint8_t *data, size_t length)
{
    if (!reserve(buffer, length))
        return false;
    memcpy(buffer->data + buffer->end, data, length);
    buffer->end += length;
    return true;
}

// --- Links ---

static void setUp(int socket)
{
    int size = SOCKET_BUFFER, on = 1;
    fcntl(socket, F_SETFL, fcntl(socket, F_GETFL, 0) | O_NONBLOCK);
    setsockopt(socket, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on); // if this fails, it is only slower
}

static struct sockaddr_in addressOf(uint32_t address, uint16_t port)
{
    struct sockaddr_in result = {0};
    result.sin_family = AF_INET;
    result.sin_port = htons(port);
    result.sin_addr.s_addr = address;
    return result;
}

static void start(Link *link, int socket)
{
    memset(link, 0, sizeof *link);
    link->socket = socket;
    link->open = true;
    link->heard = link->spoken = linkTime();
}

void linkUse(Link *link, int socket)
{
    start(link, socket);
    setUp(socket);
}

bool linkConnect(Link *link, uint32_t address, uint16_t port)
{
    struct sockaddr_in to = addressOf(address, port);
    int made = socket(AF_INET, SOCK_STREAM, 0);
    start(link, made);
    if (made < 0) {
        link->open = false;
        return false;
    }
    setUp(made);
    if (connect(made, (struct sockaddr *)&to, sizeof to) == 0 || errno == EINPROGRESS || errno == EAGAIN)
        return true;
    linkClose(link);
    return false;
}

void linkPair(Link *a, Link *b)
{
    start(a, -1);
    start(b, -1);
    a->other = b;
    b->other = a;
}

static void shut(Link *link)
{
    if (link->socket >= 0)
        close(link->socket);
    link->socket = -1;
    if (link->other) {
        link->other->open = false;
        link->other->other = NULL;
        link->other = NULL;
    }
    link->open = false;
}

void linkClose(Link *link)
{
    shut(link);
    free(link->in.data);
    free(link->out.data);
    memset(&link->in, 0, sizeof link->in);
    memset(&link->out, 0, sizeof link->out);
}

void linkSend(Link *link, CtpType type, const CtpWriter *w)
{
    if (!link->open)
        return;
    size_t length = w->length - CTP_HEADER;
    LinkBuffer *to = link->other ? &link->other->in : &link->out;
    if (w->failed || to->end - to->start > MAX_WAITING || !append(to, w->data, w->length)) {
        shut(link);
        return;
    }
    uint8_t *header = to->data + to->end - w->length;
    header[0] = type;
    for (int i = 0; i < 3; i++)
        header[1 + i] = length >> (8 * i);
    link->spoken = linkTime();
}

void linkSendEmpty(Link *link, CtpType type)
{
    uint8_t header[CTP_HEADER] = {0};
    CtpWriter w = {.data = header, .length = CTP_HEADER, .capacity = CTP_HEADER};
    linkSend(link, type, &w);
}

// Whether a call just could not do anything yet, such as while still connecting.
static bool isWaiting(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EALREADY || errno == ENOTCONN ||
           errno == EINTR;
}

void linkUpdate(Link *link)
{
    if (link->other) {
        link->heard = linkTime(); // there is nothing in between
        return;
    }
    LinkBuffer *out = &link->out, *in = &link->in;
    while (link->socket >= 0 && out->end > out->start) {
        ssize_t sent = send(link->socket, out->data + out->start, out->end - out->start, MSG_NOSIGNAL);
        if (sent > 0)
            out->start += sent;
        else if (sent < 0 && isWaiting())
            break;
        else
            shut(link);
    }
    if (out->start == out->end)
        out->start = out->end = 0;
    // No more than what is needed for a frame, so that nobody can fill the memory
    while (link->socket >= 0 && in->end - in->start < CTP_MAX_FRAME) {
        if (!reserve(in, CHUNK)) {
            shut(link);
            break;
        }
        ssize_t received = recv(link->socket, in->data + in->end, CHUNK, 0);
        if (received > 0) {
            in->end += received;
            link->heard = linkTime();
        } else if (received < 0 && isWaiting()) {
            break;
        } else {
            shut(link);
        }
    }
}

int linkReceive(Link *link, CtpReader *r)
{
    LinkBuffer *in = &link->in;
    size_t waiting = in->end - in->start;
    if (waiting >= CTP_HEADER) {
        const uint8_t *header = in->data + in->start;
        size_t length = header[1] | header[2] << 8 | (size_t)header[3] << 16;
        if (length > CTP_MAX_FRAME - CTP_HEADER) {
            shut(link);
            in->start = in->end = 0;
            return -1;
        }
        if (waiting >= CTP_HEADER + length) {
            *r = (CtpReader){.at = header + CTP_HEADER, .end = header + CTP_HEADER + length};
            in->start += CTP_HEADER + length;
            return header[0];
        }
    }
    return link->open ? 0 : -1;
}

// --- Hosting ---

static int openSocket(int type, uint16_t port)
{
    int made = socket(AF_INET, type, 0), on = 1;
    if (made < 0)
        return -1;
    fcntl(made, F_SETFL, fcntl(made, F_GETFL, 0) | O_NONBLOCK);
    setsockopt(made, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    uint32_t own = htonl(INADDR_ANY); // for UDP, any other address would leave out broadcasts
#ifdef __3DS__
    if (type == SOCK_STREAM)
        own = gethostid();
#endif
    struct sockaddr_in at = addressOf(own, port);
    if ((port == 0 || bind(made, (struct sockaddr *)&at, sizeof at) == 0) &&
        (type != SOCK_STREAM || listen(made, 4) == 0))
        return made;
    close(made);
    return -1;
}

int linkListen(uint16_t port)
{
    return openSocket(SOCK_STREAM, port);
}

int linkAccept(int listener)
{
    return listener < 0 ? -1 : accept(listener, NULL, NULL);
}

void linkCloseSocket(int socket)
{
    if (socket >= 0)
        close(socket);
}

// --- Finding games ---

#define ASK "CTP?"
#define ANSWER "CTP!"

int lanOpen(uint16_t port)
{
    int made = openSocket(SOCK_DGRAM, port), on = 1;
    if (made >= 0)
        setsockopt(made, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
    return made;
}

void lanAsk(int socket)
{
    const uint8_t message[] = {ASK[0], ASK[1], ASK[2], ASK[3], CTP_VERSION};
    struct sockaddr_in to = addressOf(htonl(INADDR_BROADCAST), CTP_PORT);
    if (socket >= 0)
        sendto(socket, message, sizeof message, MSG_NOSIGNAL, (struct sockaddr *)&to, sizeof to);
#ifdef __3DS__
    // Emulators cannot broadcast, but this finds games on the same PC.
    to = addressOf(gethostid(), CTP_PORT);
    if (socket >= 0)
        sendto(socket, message, sizeof message, MSG_NOSIGNAL, (struct sockaddr *)&to, sizeof to);
#endif
}

void lanAnswer(int socket, const LanGame *game)
{
    uint8_t asked[16], answer[512];
    struct sockaddr_in from;
    socklen_t length = sizeof from;
    if (socket < 0)
        return;
    for (int i = 0; i < CTP_PLAYERS; i++, length = sizeof from) {
        ssize_t received = recvfrom(socket, asked, sizeof asked, 0, (struct sockaddr *)&from, &length);
        if (received < 0)
            return;
        if (received < 5 || memcmp(asked, ASK, 4) != 0)
            continue;
        CtpWriter w = {.data = answer, .length = 4, .capacity = sizeof answer};
        memcpy(answer, ANSWER, 4);
        ctpPut(&w, CTP_VERSION, 1);
        ctpPut(&w, game->port, 2);
        ctpPut(&w, game->players, 1);
        ctpPut(&w, game->maxPlayers, 1);
        ctpPutString(&w, game->gameId);
        ctpPutString(&w, game->gameName);
        ctpPutString(&w, game->hostName);
        sendto(socket, answer, w.length, MSG_NOSIGNAL, (struct sockaddr *)&from, length);
    }
}

bool lanHear(int socket, LanGame *game)
{
    uint8_t answer[512];
    struct sockaddr_in from;
    socklen_t length = sizeof from;
    ssize_t received;
    while (socket >= 0 &&
           (received = recvfrom(socket, answer, sizeof answer, 0, (struct sockaddr *)&from, &length)) >= 0) {
        length = sizeof from;
        if (received < 5 || memcmp(answer, ANSWER, 4) != 0 || answer[4] != CTP_VERSION)
            continue;
        CtpReader r = {.at = answer + 5, .end = answer + received};
        game->address = from.sin_addr.s_addr;
        game->port = ctpGet(&r, 2);
        game->players = ctpGet(&r, 1);
        game->maxPlayers = ctpGet(&r, 1);
        ctpGetString(&r, game->gameId, sizeof game->gameId);
        ctpGetString(&r, game->gameName, sizeof game->gameName);
        ctpGetString(&r, game->hostName, sizeof game->hostName);
        game->heard = linkTime();
        if (!r.failed)
            return true;
    }
    return false;
}
