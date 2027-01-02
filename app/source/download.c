// SPDX-License-Identifier: MIT

#include "download.h"

#include "text.h"

#include <curl/curl.h>
#include <jansson.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define NEW_FILE "download.new"
#define BATCH 8                     // images per request
#define MAX_ANSWER (8u << 20)       // bytes of such a request, or of the list of games
#define MAX_SOURCES (8u << 20)      // bytes of all image URLs
#define MAX_PACK (64u << 20)        // without images
#define MAX_FILE INT32_MAX          // what the app can read. Games with more images go without some
#define MAX_ERROR 2048              // bytes of an error message
#define TRIES 6                     // the last after a minute. Images can take their time
#define SOON_TRIES 2                // for what someone is waiting for
#define BANNER_TRIES 3
#define PACK_TIME 300L              // seconds, as large games take the server a while
#define BATCH_TIME 150L
#define BANNER_TIME 30L
#define STALLED "CGS Games cannot be reached. Check the Internet connection."

typedef struct {
    char magic[4];
    uint16_t version, sectionCount;
    uint32_t fileSize, reserved;
    uint8_t hash[32];
} Header;

typedef struct {
    char tag[4];
    uint32_t offset, length, count;
} Section;

typedef struct {
    uint32_t thumbOffset, thumbLength, zoomOffset, zoomLength;
} ImageRecord;

_Static_assert(sizeof(Header) == 48 && sizeof(Section) == 16 && sizeof(ImageRecord) == 16, "unexpected padding");

typedef struct {
    char *data;
    size_t length, capacity, limit;
} Buffer;

// --- Requests ---

typedef struct DownloadClient Client;

struct DownloadClient {
    Download *download;
    const DownloadServer *server;
    CURL *curl;
    Buffer answer; // or the error message, if it goes to a file
    FILE *file;
    size_t written;
    bool fileFailed;
};

static bool fail(Client *client, const char *message)
{
    snprintf(client->download->message, sizeof client->download->message, "%s", message);
    return false;
}

static bool append(Buffer *buffer, const void *data, size_t length)
{
    if (length > buffer->limit - buffer->length)
        return false;
    if (buffer->length + length + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity : 4096;
        while (capacity < buffer->length + length + 1)
            capacity *= 2;
        char *grown = realloc(buffer->data, capacity);
        if (!grown)
            return false;
        buffer->data = grown;
        buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->length, data, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
    return true;
}

static size_t receive(char *data, size_t size, size_t count, void *user)
{
    Client *client = user;
    size_t length = size * count;
    long status = 0;
    curl_easy_getinfo(client->curl, CURLINFO_RESPONSE_CODE, &status);
    if (status != 200 || !client->file) {
        if (status != 200)
            client->answer.limit = MAX_ERROR;
        return append(&client->answer, data, length) || status != 200 ? length : 0;
    }
    if (length > MAX_PACK - client->written || fwrite(data, 1, length, client->file) != length) {
        client->fileFailed = true;
        return 0;
    }
    client->written += length;
    client->download->bytes = client->written;
    return length;
}

static int checkCancelled(void *user, curl_off_t total, curl_off_t now, curl_off_t upTotal, curl_off_t up)
{
    (void)total, (void)now, (void)upTotal, (void)up;
    return ((Client *)user)->download->cancelled;
}

static bool openClient(Client *client, Download *download, const DownloadServer *server)
{
    *client = (Client){.download = download, .server = server, .curl = curl_easy_init()};
    CURL *curl = client->curl;
    if (!curl)
        return fail(client, "Not enough memory");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "CGS-3DS");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, strncmp(server->site, "http:", 5) == 0 ? "http" : "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 64L * 1024);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, client);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, checkCancelled);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, client);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    if (server->roots) {
        struct curl_blob blob = {(void *)server->roots, server->rootsLength, CURL_BLOB_NOCOPY};
        curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
    }
    return true;
}

static void closeClient(Client *client)
{
    if (client->curl)
        curl_easy_cleanup(client->curl);
    free(client->answer.data);
}

// The server says what is wrong as JSON.
static bool failWithAnswer(Client *client, long status)
{
    char text[sizeof client->download->message];
    json_t *json = json_loadb(client->answer.data ? client->answer.data : "", client->answer.length, 0, NULL);
    const char *message = json_string_value(json_object_get(json, "message"));
    if (message)
        textCopy(text, sizeof text, message, strlen(message));
    else
        snprintf(text, sizeof text, "CGS Games answers with error %ld", status);
    json_decref(json);
    return fail(client, text);
}

static bool failWithCurl(Client *client, CURLcode code)
{
    char text[sizeof client->download->message];
    switch (code) {
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_CONNECT:
    case CURLE_OPERATION_TIMEDOUT:
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING:
    case CURLE_PARTIAL_FILE: return fail(client, STALLED);
    case CURLE_PEER_FAILED_VERIFICATION:
        return fail(client, "The connection is not secure. Check the date and time of the console.");
    default:
        snprintf(text, sizeof text, "The download failed: %s", curl_easy_strerror(code));
        return fail(client, text);
    }
}

// Waits before another try, for longer each time. Returns false if cancelled.
static bool waitToRetry(Client *client, int attempt)
{
    client->download->waiting = true;
    for (int i = 0; i < (10 << attempt) && !client->download->cancelled; i++)
        nanosleep(&(struct timespec){.tv_nsec = 200000000}, NULL);
    client->download->waiting = false;
    return !client->download->cancelled;
}

// Fetches a path of the site: to the file if there is one, else to the answer. Tries again if the server or the
// network is not available.
static bool request(Client *client, const char *path, const char *body, FILE *file, long time, int tries)
{
    CURL *curl = client->curl;
    char url[DOWNLOAD_URL * 3 + 256];
    snprintf(url, sizeof url, "%s%s", client->server->site, path);
    struct curl_slist *headers = curl_slist_append(NULL, "API-Version: 1");
    if (headers && body)
        headers = curl_slist_append(headers, "Content-Type: text/plain");
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, time);
    if (body)
        curl_easy_setopt(curl, CURLOPT_COPYPOSTFIELDS, body);
    else
        curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);

    bool done = false;
    for (int attempt = 0; !done; attempt++) {
        client->file = file;
        client->written = client->answer.length = 0;
        client->answer.limit = MAX_ANSWER;
        client->fileFailed = false;
        if (file && (fseek(file, 0, SEEK_SET) != 0 || ftruncate(fileno(file), 0) != 0)) {
            fail(client, "The SD card cannot be written to");
            break;
        }
        CURLcode code = curl_easy_perform(curl);
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        if (client->download->cancelled) {
            fail(client, "Cancelled");
            break;
        }
        if (code == CURLE_OK && status == 200) {
            done = true;
            break;
        }
        if (client->fileFailed) {
            fail(client, "The SD card cannot be written to. It may be full.");
            break;
        }
        bool temporary;
        if (code == CURLE_OK) {
            failWithAnswer(client, status);
            temporary = status == 429 || status >= 500;
        } else {
            failWithCurl(client, code);
            temporary = code != CURLE_PEER_FAILED_VERIFICATION && code != CURLE_WRITE_ERROR &&
                        code != CURLE_OUT_OF_MEMORY && code != CURLE_UNSUPPORTED_PROTOCOL;
        }
        if (!temporary || attempt + 1 >= tries || !waitToRetry(client, attempt))
            break;
    }
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, NULL);
    curl_slist_free_all(headers);
    return done;
}

// --- Packs ---

typedef struct {
    FILE *file;
    Header header;
    Section thumbs, zooms, images, sources;
    uint32_t thumbsEntry, zoomsEntry; // where their entries in the section table are
    char *urls;                       // one after the other, each with its NUL
    ImageRecord *records;
    uint32_t end; // of the file
    bool full;    // without room for more images
} Part;

static void closePart(Part *part)
{
    if (part->file)
        fclose(part->file);
    free(part->urls);
    free(part->records);
    *part = (Part){0};
}

static bool readAt(FILE *file, uint32_t offset, void *data, size_t length)
{
    return fseek(file, (long)offset, SEEK_SET) == 0 && fread(data, 1, length, file) == length;
}

static bool writeAt(FILE *file, uint32_t offset, const void *data, size_t length)
{
    return fseek(file, (long)offset, SEEK_SET) == 0 && fwrite(data, 1, length, file) == length;
}

// What was written so far survives when the console is turned off.
static bool flush(FILE *file)
{
    return fflush(file) == 0 && fsync(fileno(file)) == 0;
}

// Reads the header and the section table. The images belong after all the sections.
static bool readTable(Part *part)
{
    Header *header = &part->header;
    if (!readAt(part->file, 0, header, sizeof *header) || memcmp(header->magic, "CGSP", 4) != 0 || header->version != 1)
        return false;
    bool found[4] = {false};
    for (uint32_t i = 0; i < header->sectionCount; i++) {
        Section section;
        uint32_t entry = sizeof *header + i * sizeof section;
        if (!readAt(part->file, entry, &section, sizeof section))
            return false;
        static const char tags[4][5] = {"THMB", "ZOOM", "IMGS", "ISRC"};
        Section *const sections[4] = {&part->thumbs, &part->zooms, &part->images, &part->sources};
        for (int t = 0; t < 4; t++)
            if (memcmp(section.tag, tags[t], 4) == 0) {
                *sections[t] = section;
                found[t] = true;
                if (t == 0)
                    part->thumbsEntry = entry;
                else if (t == 1)
                    part->zoomsEntry = entry;
            }
    }
    uint32_t base = part->thumbs.offset;
    return found[0] && found[1] && found[2] && found[3] && part->zooms.offset == base && base <= MAX_PACK &&
           part->images.count <= base / sizeof(ImageRecord) &&
           part->images.length == part->images.count * sizeof(ImageRecord) && part->images.offset <= base &&
           part->images.length <= base - part->images.offset && part->sources.count == part->images.count &&
           part->sources.offset <= base && part->sources.length <= base - part->sources.offset &&
           part->sources.length <= MAX_SOURCES;
}

static bool openPart(Part *part, const char *path)
{
    *part = (Part){.file = fopen(path, "r+b")};
    if (!part->file || !readTable(part) || fseek(part->file, 0, SEEK_END) != 0)
        return false;
    long end = ftell(part->file);
    if (end < (long)part->thumbs.offset)
        return false;
    part->end = end;
    return true;
}

// Reads the list of images, and what is there of them.
static const char *readImages(Part *part)
{
    uint32_t length = part->sources.length, count = part->images.count, base = part->thumbs.offset;
    part->urls = malloc(length + 1);
    part->records = malloc(part->images.length + 1);
    if (!part->urls || !part->records)
        return "Not enough memory";
    if (!readAt(part->file, part->sources.offset, part->urls, length) ||
        !readAt(part->file, part->images.offset, part->records, part->images.length))
        return "The SD card cannot be read";
    part->urls[length] = '\0';
    uint32_t urls = 0;
    for (uint32_t i = 0; i < length; i++)
        urls += part->urls[i] == '\0';
    if (urls < count)
        return "CGS Games sent a damaged pack";
    for (uint32_t i = 0; i < count; i++) {
        ImageRecord *record = &part->records[i];
        uint64_t thumbEnd = (uint64_t)record->thumbOffset + record->thumbLength;
        uint64_t zoomEnd = (uint64_t)record->zoomOffset + record->zoomLength;
        if (thumbEnd > part->end - base || zoomEnd > part->end - base)
            *record = (ImageRecord){0};
    }
    return NULL;
}

// Adds the images of an answer: first the lengths of all, then a thumbnail and a zoom texture of each.
static bool addImages(Client *client, Part *part, const uint32_t *images, uint32_t count)
{
    const Buffer *answer = &client->answer;
    uint32_t lengths[BATCH][2], start = count * sizeof *lengths, base = part->thumbs.offset;
    if (answer->length < start)
        return fail(client, "CGS Games sent damaged images");
    memcpy(lengths, answer->data, start);
    uint64_t total = 0;
    for (uint32_t i = 0; i < count; i++)
        for (int k = 0; k < 2; k++)
            total += ((uint64_t)lengths[i][k] + 3) & ~3ull;
    if (total != answer->length - start)
        return fail(client, "CGS Games sent damaged images");
    if (total == 0)
        return true;
    if (part->end + total > MAX_FILE) {
        part->full = true;
        return true;
    }
    // First the images, then the records that point to them.
    bool written = writeAt(part->file, part->end, answer->data + start, total) && flush(part->file);
    uint32_t offset = part->end - base;
    for (uint32_t i = 0; i < count && written; i++) {
        if (lengths[i][0] == 0 || lengths[i][1] == 0)
            continue;
        ImageRecord *record = &part->records[images[i]];
        record->thumbOffset = offset;
        record->thumbLength = lengths[i][0];
        offset += (lengths[i][0] + 3) & ~3u;
        record->zoomOffset = offset;
        record->zoomLength = lengths[i][1];
        offset += (lengths[i][1] + 3) & ~3u;
        written = writeAt(part->file, part->images.offset + images[i] * sizeof *record, record, sizeof *record);
        client->download->done++;
    }
    if (!written)
        return fail(client, "The SD card cannot be written to. It may be full.");
    part->end += total;
    client->download->bytes = part->end;
    return true;
}

static uint32_t missingImages(const Part *part)
{
    uint32_t missing = 0;
    for (uint32_t i = 0; i < part->images.count; i++)
        missing += part->records[i].zoomLength == 0;
    return missing;
}

static bool downloadImages(Client *client, Part *part)
{
    uint32_t count = part->images.count;
    client->download->done = count - missingImages(part);
    client->download->total = count;
    client->download->bytes = part->end;
    char *body = malloc(part->sources.length + BATCH + 1);
    if (!body)
        return fail(client, "Not enough memory");
    bool good = true;
    // Some images fail only the first time.
    for (int pass = 0; pass < 2 && good && !part->full && missingImages(part) > 0; pass++) {
        const char *url = part->urls;
        uint32_t images[BATCH], batch = 0;
        size_t length = 0;
        for (uint32_t i = 0; i < count && good && !part->full; i++) {
            size_t urlLength = strlen(url);
            if (part->records[i].zoomLength == 0) {
                memcpy(body + length, url, urlLength);
                length += urlLength;
                body[length++] = '\n';
                images[batch++] = i;
            }
            url += urlLength + 1;
            if (batch == BATCH || (i + 1 == count && batch > 0)) {
                body[length] = '\0';
                good = request(client, "/api/3ds/images", body, NULL, BATCH_TIME, TRIES) &&
                       addImages(client, part, images, batch);
                batch = length = 0;
            }
        }
    }
    free(body);
    client->download->missing = missingImages(part);
    return good;
}

// Makes the file a proper pack. The header comes last, as only then it can be opened.
static bool finish(Client *client, Part *part)
{
    uint32_t length = part->end - part->thumbs.offset;
    part->thumbs.length = part->zooms.length = length;
    part->header.fileSize = part->end;
    return (writeAt(part->file, part->thumbsEntry, &part->thumbs, sizeof part->thumbs) &&
            writeAt(part->file, part->zoomsEntry, &part->zooms, sizeof part->zooms) && flush(part->file) &&
            writeAt(part->file, 0, &part->header, sizeof part->header) && flush(part->file)) ||
           fail(client, "The SD card cannot be written to. It may be full.");
}

static bool fetchPack(Client *client, const char *url, const char *path)
{
    char *escaped = curl_easy_escape(client->curl, url, 0);
    char query[DOWNLOAD_URL * 3 + 32];
    snprintf(query, sizeof query, "/api/3ds/pack?url=%s", escaped ? escaped : "");
    curl_free(escaped);
    FILE *file = fopen(path, "wb");
    if (!file)
        return fail(client, "The SD card cannot be written to");
    bool good = request(client, query, NULL, file, PACK_TIME, SOON_TRIES);
    if (fclose(file) != 0 && good)
        good = fail(client, "The SD card cannot be written to. It may be full.");
    client->file = NULL;
    return good;
}

// Opens what there is of the last download if it is of this pack, else starts with the pack.
static bool startPart(Client *client, Part *part, const char *newPath, const char *partPath)
{
    Part fresh;
    bool valid = openPart(&fresh, newPath) && fresh.header.fileSize == fresh.end && fresh.end == fresh.thumbs.offset;
    Header header = fresh.header;
    closePart(&fresh);
    if (!valid)
        return fail(client, "CGS Games sent a damaged pack");
    bool same = openPart(part, partPath) && memcmp(part->header.hash, header.hash, sizeof header.hash) == 0 &&
                part->thumbs.offset == header.fileSize;
    if (!same) {
        closePart(part);
        remove(partPath);
        if (rename(newPath, partPath) != 0 || !openPart(part, partPath))
            return fail(client, "The SD card cannot be written to");
    }
    const char *error = readImages(part);
    return !error || fail(client, error);
}

bool downloadGame(Download *download, const DownloadServer *server, const char *url, const char *folder)
{
    *download = (Download){.cancelled = download->cancelled};
    char newPath[256], partPath[256];
    snprintf(newPath, sizeof newPath, "%s/" NEW_FILE, folder);
    snprintf(partPath, sizeof partPath, "%s/" DOWNLOAD_FILE, folder);
    Client client;
    Part part = {0};
    bool good = openClient(&client, download, server) && fetchPack(&client, url, newPath) &&
                startPart(&client, &part, newPath, partPath) && downloadImages(&client, &part) &&
                finish(&client, &part);
    closePart(&part);
    closeClient(&client);
    remove(newPath);
    return good;
}

// --- List of games ---

static int compareListings(const void *a, const void *b)
{
    const DownloadListing *first = a, *second = b;
    int order = strcasecmp(first->name, second->name);
    return order ? order : strcasecmp(first->creator, second->creator);
}

static void copyField(char *out, size_t size, const json_t *game, const char *name)
{
    const char *text = json_string_value(json_object_get(game, name));
    textCopy(out, size, text ? text : "", text ? strlen(text) : 0);
}

// Some are on the site itself, such as /CardBack.png.
static void copyBanner(DownloadListing *listing, const json_t *game, const char *site)
{
    const char *url = json_string_value(json_object_get(game, "bannerImageUrl"));
    const char *start = url && url[0] == '/' && url[1] != '/' ? site : "";
    int length = snprintf(listing->banner, sizeof listing->banner, "%s%s", start, url ? url : "");
    if (length < 0 || (size_t)length >= sizeof listing->banner)
        listing->banner[0] = '\0';
}

bool downloadListings(Download *download, const DownloadServer *server, DownloadListing **listings, int *count)
{
    *download = (Download){.cancelled = download->cancelled};
    *listings = NULL;
    *count = 0;
    Client client;
    bool good = openClient(&client, download, server) && request(&client, "/api/games", NULL, NULL, 60, SOON_TRIES);
    if (good) {
        json_t *games = json_loadb(client.answer.data, client.answer.length, 0, NULL);
        size_t length = json_array_size(games);
        *listings = calloc(length + 1, sizeof **listings);
        if (!json_is_array(games))
            good = fail(&client, "CGS Games sent no list of games");
        else if (!*listings)
            good = fail(&client, "Not enough memory");
        for (size_t i = 0; i < length && good; i++) {
            const json_t *game = json_array_get(games, i);
            DownloadListing *listing = &(*listings)[*count];
            const char *url = json_string_value(json_object_get(game, "autoUpdateUrl"));
            copyField(listing->name, sizeof listing->name, game, "name");
            copyField(listing->creator, sizeof listing->creator, game, "username");
            copyField(listing->copyright, sizeof listing->copyright, game, "copyright");
            copyField(listing->url, sizeof listing->url, game, "autoUpdateUrl");
            copyBanner(listing, game, server->site);
            if (listing->name[0] && url && *url && strlen(url) < sizeof listing->url)
                (*count)++;
        }
        json_decref(games);
        if (*listings)
            qsort(*listings, *count, sizeof **listings, compareListings);
    }
    closeClient(&client);
    return good;
}

// --- Banners ---

DownloadClient *downloadOpen(Download *download, const DownloadServer *server)
{
    Client *client = malloc(sizeof *client);
    if (client && !openClient(client, download, server)) {
        free(client);
        client = NULL;
    }
    return client;
}

void downloadClose(DownloadClient *client)
{
    if (client)
        closeClient(client);
    free(client);
}

bool downloadBanner(DownloadClient *client, const char *url, void **data, size_t *length)
{
    if (!request(client, "/api/3ds/images", url, NULL, BANNER_TIME, BANNER_TRIES))
        return false;
    // The lengths of the thumbnail and of the zoom texture, then both of them.
    const Buffer *answer = &client->answer;
    uint32_t lengths[2];
    if (answer->length < sizeof lengths)
        return fail(client, "CGS Games sent damaged images");
    memcpy(lengths, answer->data, sizeof lengths);
    uint64_t start = sizeof lengths + (((uint64_t)lengths[0] + 3) & ~3ull);
    if (lengths[1] == 0)
        return fail(client, "The banner cannot be had");
    if (start + lengths[1] > answer->length)
        return fail(client, "CGS Games sent damaged images");
    *data = malloc(lengths[1]);
    if (!*data)
        return fail(client, "Not enough memory");
    memcpy(*data, answer->data + start, lengths[1]);
    *length = lengths[1];
    return true;
}
