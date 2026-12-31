// SPDX-License-Identifier: MIT
//
// UTF-8 text. Standard C only.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Copies as much as fits in size bytes without splitting a character.
void textCopy(char *out, size_t size, const char *text, size_t length);

// Reads one character and moves on to the next. Returns 0 at the end.
uint32_t textNext(const char **text);

// Whether text contains part, ignoring case.
bool textContains(const char *text, const char *part);

// Whether both are the same, ignoring case.
bool textSame(const char *a, const char *b);

// Picks one of the language codes for a wanted one, ignoring case: pt-BR, else pt; and pt also takes
// pt-BR. Otherwise the fallback, if it is there. Returns its index, or -1.
int textPickLanguage(const char *const *codes, int count, const char *wanted, const char *fallback);

// A whole number with an optional sign, and nothing else but spaces around it. Returns false if it
// is not one or does not fit.
bool textInteger(const char *text, size_t length, int32_t *value);
