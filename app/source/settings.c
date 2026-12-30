// SPDX-License-Identifier: MIT

#include "settings.h"

#include "text.h"
#include "ui.h"

#include <jansson.h>
#include <string.h>

Settings g_settings = {.hideReprints = true}; // as in CGS

static char s_path[128];
static Settings s_saved;
static bool s_hasFont = true;

static const char *consoleLanguage(void)
{
    static const char *const codes[] = {
        [CFG_LANGUAGE_JP] = "ja", [CFG_LANGUAGE_EN] = "en",      [CFG_LANGUAGE_FR] = "fr", [CFG_LANGUAGE_DE] = "de",
        [CFG_LANGUAGE_IT] = "it", [CFG_LANGUAGE_ES] = "es",      [CFG_LANGUAGE_ZH] = "zh-Hans",
        [CFG_LANGUAGE_KO] = "ko", [CFG_LANGUAGE_NL] = "nl",      [CFG_LANGUAGE_PT] = "pt",
        [CFG_LANGUAGE_RU] = "ru", [CFG_LANGUAGE_TW] = "zh-Hant",
    };
    u8 language = CFG_LANGUAGE_EN;
    if (R_SUCCEEDED(cfguInit())) {
        if (R_FAILED(CFGU_GetSystemLanguage(&language)))
            language = CFG_LANGUAGE_EN;
        cfguExit();
    }
    return language < sizeof codes / sizeof *codes ? codes[language] : "en";
}

static const char *wantedLanguage(void)
{
    static const char *console;
    if (!console)
        console = consoleLanguage();
    return g_settings.language[0] ? g_settings.language : console;
}

bool settingsSetLanguage(const char *language)
{
    char copy[sizeof g_settings.language];
    textCopy(copy, sizeof copy, language, strlen(language)); // it may be the setting itself
    strcpy(g_settings.language, copy);
    s_hasFont = uiSetLanguage(wantedLanguage());
    if (!s_hasFont)
        uiSetLanguage("en");
    return s_hasFont;
}

bool settingsHasFont(void)
{
    return s_hasFont;
}

const char *settingsLanguage(void)
{
    return s_hasFont ? wantedLanguage() : "en";
}

void settingsLoad(const char *path)
{
    textCopy(s_path, sizeof s_path, path, strlen(path));
    json_t *file = json_load_file(path, 0, NULL);
    const char *language = json_string_value(json_object_get(file, "language"));
    g_settings.hideReprints = !json_is_false(json_object_get(file, "hideReprints"));
    settingsSetLanguage(language ? language : "");
    json_decref(file);
    s_saved = g_settings;
}

void settingsSave(void)
{
    if (strcmp(s_saved.language, g_settings.language) == 0 && s_saved.hideReprints == g_settings.hideReprints)
        return;
    json_t *file = json_pack("{s:s, s:b}", "language", g_settings.language, "hideReprints", g_settings.hideReprints);
    if (file && json_dump_file(file, s_path, JSON_INDENT(2)) == 0)
        s_saved = g_settings;
    json_decref(file);
}
