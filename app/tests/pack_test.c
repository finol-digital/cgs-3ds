// SPDX-License-Identifier: MIT
//
// Tests pack.c on a PC with real packs:
//   cc -std=c11 -Wall -Wextra -fsanitize=address,undefined app/tests/pack_test.c app/source/pack.c
//   ./a.out packs/*.cgspack
// Reads everything in each pack, then damages copies of it in many ways: opening those must either
// fail with a message or leave a pack that is safe to read.

#include "../source/pack.h"

#include <stdlib.h>
#include <string.h>

#define COPY "pack_test.tmp"
#define IMAGE_CAPACITY (1u << 20)

// The text to show, in the current language.
static unsigned readTexts(const Pack *pack)
{
    unsigned sum = 0;
    for (uint32_t i = 0; i < pack->labelCount; i++)
        sum += strlen(packTranslate(pack, i, ""));
    for (uint32_t i = 0; i < pack->cardCount; i++) {
        const PackCard *card = &pack->cards[i];
        sum += strlen(packCardName(pack, card)) + strlen(packSetName(pack, card->set));
        for (uint32_t p = 0; p < pack->propertyCount; p++)
            sum += strlen(packPropertyText(pack, card, p));
    }
    for (uint32_t i = 0; i < pack->deckCount; i++)
        sum += strlen(packDeckName(pack, i));
    return sum;
}

static unsigned readAll(Pack *pack, unsigned char *image)
{
    unsigned sum = readTexts(pack);
    for (uint32_t i = 0; i < pack->languageCount && i < 100; i++) {
        sum += strlen(packString(pack, pack->languages[i].code));
        packSetLanguage(pack, i);
        sum += readTexts(pack);
    }
    packSetLanguage(pack, -1);
    for (uint32_t i = 0; i < pack->cardCount; i++) {
        const PackCard *card = &pack->cards[i];
        sum += strlen(packString(pack, card->id)) + strlen(packString(pack, card->name));
        sum += strlen(packString(pack, pack->sets[card->set].name));
        if (card->back != PACK_NONE)
            sum += strlen(packString(pack, pack->backs[card->back].id));
        for (uint32_t p = 0; p < pack->propertyCount; p++)
            sum += strlen(packProperty(pack, card, p)) + strlen(packRawProperty(pack, card, p));
    }
    for (uint32_t i = 0; i < pack->deckCount; i++) {
        const PackDeck *deck = &pack->decks[i];
        sum += strlen(packString(pack, deck->name));
        for (uint32_t n = 0; n < deck->count && n < 100000; n++)
            sum += pack->cards[pack->deckCards[deck->first + n].card].order;
    }
    for (uint32_t i = 0; i < pack->imageCount; i++)
        sum += packReadImage(pack, i, false, image, IMAGE_CAPACITY) +
               packReadImage(pack, i, true, image, IMAGE_CAPACITY);
    return sum;
}

static void writeCopy(const unsigned char *data, size_t length)
{
    FILE *file = fopen(COPY, "wb");
    if (!file || fwrite(data, 1, length, file) != length || fclose(file) != 0) {
        fprintf(stderr, "cannot write %s\n", COPY);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    unsigned char *image = malloc(IMAGE_CAPACITY);
    if (argc < 2 || !image) {
        fprintf(stderr, "usage: pack_test <pack>...\n");
        return 2;
    }
    srand(1);
    for (int a = 1; a < argc; a++) {
        Pack pack;
        const char *error = packOpen(&pack, argv[a]);
        if (error || pack.cardCount == 0 || pack.imageCount == 0) {
            fprintf(stderr, "%s: %s\n", argv[a], error ? error : "empty");
            return 1;
        }
        for (uint32_t i = 0; i < pack.imageCount; i++)
            if (!packReadImage(&pack, i, false, image, IMAGE_CAPACITY) ||
                !packReadImage(&pack, i, true, image, IMAGE_CAPACITY)) {
                fprintf(stderr, "%s: image %u cannot be read\n", argv[a], (unsigned)i);
                return 1;
            }
        for (uint32_t i = 0; i < pack.languageCount; i++)
            if ((error = packSetLanguage(&pack, i))) {
                fprintf(stderr, "%s: language %u: %s\n", argv[a], (unsigned)i, error);
                return 1;
            }
        readAll(&pack, image);

        Pack cover;
        if ((error = packOpenCover(&cover, argv[a])) || cover.imageCount != pack.imageCount ||
            cover.metaLength != pack.metaLength || memcmp(cover.meta, pack.meta, pack.metaLength) != 0 ||
            memcmp(cover.images, pack.images, pack.imageCount * sizeof *pack.images) != 0) {
            fprintf(stderr, "%s: cover: %s\n", argv[a], error ? error : "differs from the pack");
            return 1;
        }
        packClose(&cover);

        // Keep only the start of the file, which holds all the parts that are parsed, so that the
        // copies are quick to write. The images then point at small pieces of that.
        uint32_t cards = pack.cardCount;
        size_t length = pack.thumbs.offset;
        packClose(&pack);
        unsigned char *data = malloc(length), *bad = malloc(length);
        FILE *file = fopen(argv[a], "rb");
        if (!data || !bad || !file || fread(data, 1, length, file) != length)
            return 1;
        fclose(file);
        uint32_t size = length, zero = 0;
        memcpy(data + 8, &size, 4);
        for (int i = 0; i < data[6]; i++) {
            unsigned char *entry = data + 48 + i * 16;
            if (memcmp(entry, "IMGS", 4) == 0) {
                uint32_t offset, count;
                memcpy(&offset, entry + 4, 4);
                memcpy(&count, entry + 12, 4);
                for (uint32_t n = 0; n < count; n++) {
                    PackImage small = {n, 100, n * 2, 200};
                    memcpy(data + offset + n * sizeof small, &small, sizeof small);
                }
            }
            if (memcmp(entry, "THMB", 4) == 0 || memcmp(entry, "ZOOM", 4) == 0) {
                memcpy(entry + 4, &zero, 4);
                memcpy(entry + 8, &size, 4);
            }
        }

        writeCopy(data, length);
        if ((error = packOpen(&pack, COPY))) {
            fprintf(stderr, "%s: undamaged copy: %s\n", argv[a], error);
            return 1;
        }
        packClose(&pack);

        int opened = 0, refused = 0;
        for (int i = 0; i < 3000; i++) {
            memcpy(bad, data, length);
            size_t cut = length;
            if (i % 10 == 0)
                cut = rand() % length;
            else
                for (int n = rand() % 4; n >= 0; n--) {
                    // Half of the damage goes to the header and section table.
                    size_t at = rand() % (rand() % 2 ? 224 : length);
                    bad[at] = rand() % 3 ? rand() : 0xFF;
                }
            writeCopy(bad, cut);
            if (!packOpenCover(&pack, COPY)) {
                readAll(&pack, image);
                packClose(&pack);
            }
            if (packOpen(&pack, COPY)) {
                refused++;
                continue;
            }
            opened++;
            if (pack.cardCount < 100000)
                readAll(&pack, image);
            packClose(&pack);
        }
        free(data);
        free(bad);
        printf("%s: %u cards; damaged copies: %d refused, %d read safely\n", argv[a], (unsigned)cards, refused,
               opened);
    }
    free(image);
    remove(COPY);
    return 0;
}
