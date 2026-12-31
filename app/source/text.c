// SPDX-License-Identifier: MIT

#include "text.h"

#include <string.h>

void textCopy(char *out, size_t size, const char *text, size_t length)
{
    if (length >= size) {
        length = size - 1;
        while (length > 0 && ((unsigned char)text[length] & 0xC0) == 0x80)
            length--;
    }
    memcpy(out, text, length);
    out[length] = '\0';
}

uint32_t textNext(const char **text)
{
    const unsigned char *p = (const unsigned char *)*text;
    uint32_t c = *p;
    if (c == 0)
        return 0;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more)
        c &= 0x3F >> more;
    for (p++; more > 0 && (*p & 0xC0) == 0x80; more--)
        c = c << 6 | (*p++ & 0x3F);
    *text = (const char *)p;
    return c ? c : 0xFFFD;
}

// Covers the Latin, Greek and Cyrillic alphabets. The C library knows only ASCII on the 3DS.
static uint32_t lower(uint32_t c)
{
    if (c < 0x80)
        return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3AB && c != 0x3A2) ||
        (c >= 0x410 && c <= 0x42F))
        return c + 32;
    if (c >= 0x400 && c <= 0x40F)
        return c + 80;
    if (c == 0x178)
        return 0xFF;
    // Pairs of an upper and a lower case letter, except the Turkish i.
    if ((c >= 0x100 && c <= 0x137 && c != 0x130 && c != 0x131) || (c >= 0x14A && c <= 0x177) ||
        (c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF) || (c >= 0x1E00 && c <= 0x1E95) ||
        (c >= 0x1EA0 && c <= 0x1EFF))
        return c | 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E))
        return c + (c & 1);
    return c;
}

static bool startsWith(const char *text, const char *part)
{
    while (*part)
        if (lower(textNext(&text)) != lower(textNext(&part)))
            return false;
    return true;
}

bool textContains(const char *text, const char *part)
{
    do {
        if (startsWith(text, part))
            return true;
    } while (textNext(&text));
    return false;
}

bool textSame(const char *a, const char *b)
{
    uint32_t c;
    do {
        c = lower(textNext(&a));
        if (c != lower(textNext(&b)))
            return false;
    } while (c);
    return true;
}

static int findLanguage(const char *const *codes, int count, const char *code, size_t length, bool longer)
{
    for (int i = 0; i < count; i++) {
        size_t n = 0;
        while (n < length && codes[i][n] && lower((unsigned char)codes[i][n]) == lower((unsigned char)code[n]))
            n++;
        if (n == length && (codes[i][n] == '\0' || (longer && codes[i][n] == '-')))
            return i;
    }
    return -1;
}

int textPickLanguage(const char *const *codes, int count, const char *wanted, const char *fallback)
{
    size_t length = strlen(wanted);
    while (length > 0) {
        int found = findLanguage(codes, count, wanted, length, false);
        if (found >= 0)
            return found;
        while (length > 0 && wanted[--length] != '-')
            ;
    }
    int found = wanted[0] && !strchr(wanted, '-') ? findLanguage(codes, count, wanted, strlen(wanted), true) : -1;
    if (found >= 0 || !fallback[0])
        return found;
    return findLanguage(codes, count, fallback, strlen(fallback), false);
}

static bool isSpace(char c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

bool textInteger(const char *text, size_t length, int32_t *value)
{
    const char *end = text + length;
    while (text < end && isSpace(*text))
        text++;
    while (end > text && isSpace(end[-1]))
        end--;
    bool negative = text < end && *text == '-';
    if (text < end && (*text == '-' || *text == '+'))
        text++;
    if (text == end)
        return false;
    int64_t number = 0;
    for (; text < end; text++) {
        if (*text < '0' || *text > '9')
            return false;
        number = number * 10 + (*text - '0');
        if (number > (int64_t)INT32_MAX + negative)
            return false;
    }
    *value = (int32_t)(negative ? -number : number);
    return true;
}
