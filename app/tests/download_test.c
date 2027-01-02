// SPDX-License-Identifier: MIT
//
// Tests download.c on a PC with a server that fails now and then:
//   cc -std=gnu11 -Wall -Wextra -o download_test app/tests/download_test.c app/source/{download,pack,text}.c -lcurl -ljansson
//   python3 app/tests/download_server.py packs/Mahjong.cgspack 8765 &
//   ./download_test packs/Mahjong.cgspack http://127.0.0.1:8765
// Or with a real one, which leaves the pack in the current folder as download.part:
//   ./download_test https://cgs.games www.cardgamesimulator.com/games/Mahjong/cgs.json

#include "../source/download.h"
#include "../source/pack.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

#define IMAGE_CAPACITY (1u << 20)

static Download s_download;

static void *cancelSoon(void *after)
{
    while (s_download.done < *(uint32_t *)after)
        usleep(1000);
    s_download.cancelled = true;
    return NULL;
}

static void compare(Pack *original, Pack *pack)
{
    unsigned char *a = malloc(IMAGE_CAPACITY), *b = malloc(IMAGE_CAPACITY);
    CHECK(a && b && pack->imageCount == original->imageCount && pack->cardCount == original->cardCount);
    for (uint32_t i = 0; i < pack->imageCount; i++)
        for (int zoom = 0; zoom < 2; zoom++) {
            size_t length = packReadImage(original, i, zoom, a, IMAGE_CAPACITY);
            CHECK(length > 0 && packReadImage(pack, i, zoom, b, IMAGE_CAPACITY) == length);
            CHECK(memcmp(a, b, length) == 0);
        }
    free(a);
    free(b);
}

static int downloadReal(const DownloadServer *server, const char *url)
{
    bool good = downloadGame(&s_download, server, url, ".");
    if (!good) {
        fprintf(stderr, "%s\n", s_download.message);
        return 1;
    }
    Pack pack;
    const char *error = packOpen(&pack, DOWNLOAD_FILE);
    printf("%s: %u cards, %u of %u images, %u bytes\n", error ? error : "good", (unsigned)pack.cardCount,
           (unsigned)s_download.done, (unsigned)s_download.total, (unsigned)s_download.bytes);
    packClose(&pack);
    return error != NULL;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: download_test <pack> <test server>, or <site> <url>\n");
        return 2;
    }
    if (strncmp(argv[1], "http", 4) == 0)
        return downloadReal(&(DownloadServer){.site = argv[1]}, argv[2]);

    const DownloadServer server = {.site = argv[2]};
    Pack original, pack;
    CHECK(!packOpen(&original, argv[1]));
    remove(DOWNLOAD_FILE);

    DownloadListing *listings;
    int count;
    CHECK(downloadListings(&s_download, &server, &listings, &count) && count == 2);
    CHECK(strcmp(listings[0].name, "Alpha") == 0 && strcmp(listings[0].url, "https://a & b") == 0);
    CHECK(strcmp(listings[1].name, "beta") == 0 && strcmp(listings[1].creator, "someone") == 0);
    char address[DOWNLOAD_URL];
    snprintf(address, sizeof address, "%s/CardBack.png", argv[2]);
    CHECK(strcmp(listings[0].banner, address) == 0 && strcmp(listings[1].banner, "https://example.com/1") == 0);

    // More than three, so that some requests fail at first.
    DownloadClient *client = downloadOpen(&s_download, &server);
    CHECK(client);
    for (uint32_t i = 0; i < 8; i++) {
        static unsigned char expected[IMAGE_CAPACITY];
        void *data;
        size_t length;
        snprintf(address, sizeof address, "https://example.com/%u", (unsigned)(i % 4));
        CHECK(downloadBanner(client, address, &data, &length));
        CHECK(packReadImage(&original, i % 4, true, expected, sizeof expected) == length);
        CHECK(memcmp(data, expected, length) == 0);
        free(data);
    }
    void *none;
    size_t noLength;
    CHECK(!downloadBanner(client, "https://example.com/none", &none, &noLength));
    downloadClose(client);
    free(listings);

    CHECK(!downloadGame(&s_download, &server, "missing", "."));
    CHECK(strcmp(s_download.message, "The game has no cards.") == 0);
    CHECK(!downloadGame(&s_download, &server, "broken", "."));
    CHECK(strcmp(s_download.message, "CGS Games sent a damaged pack") == 0);
    CHECK(access(DOWNLOAD_FILE, F_OK) != 0 && access("download.new", F_OK) != 0);

    // Stop, and continue from there.
    pthread_t thread;
    uint32_t after = 10;
    s_download.done = 0;
    CHECK(pthread_create(&thread, NULL, cancelSoon, &after) == 0);
    CHECK(!downloadGame(&s_download, &server, "good & well", "."));
    pthread_join(thread, NULL);
    uint32_t done = s_download.done, bytes = s_download.bytes;
    CHECK(done >= 10 && done < original.imageCount);
    CHECK(packOpen(&pack, DOWNLOAD_FILE) != NULL); // not yet
    s_download.cancelled = false;
    CHECK(downloadGame(&s_download, &server, "good & well", "."));
    CHECK(s_download.done == original.imageCount && s_download.missing == 0 && s_download.bytes > bytes);
    CHECK(!packOpen(&pack, DOWNLOAD_FILE));
    compare(&original, &pack);
    packClose(&pack);

    // What was there already is not downloaded again, and what was cut off is.
    CHECK(truncate(DOWNLOAD_FILE, (long)s_download.bytes - 100) == 0);
    bytes = s_download.bytes;
    CHECK(downloadGame(&s_download, &server, "good & well", ".") && !packOpen(&pack, DOWNLOAD_FILE));
    compare(&original, &pack);
    CHECK(s_download.bytes > bytes - 100 && s_download.bytes < bytes + (2u << 20));
    packClose(&pack);
    packClose(&original);
    remove(DOWNLOAD_FILE);
    printf("download: passed\n");
    return 0;
}
