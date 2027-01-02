// SPDX-License-Identifier: MIT

#include "settings.h"

#include "text.h"
#include "ui.h"

#include <jansson.h>
#include <string.h>

#define MAX_SIDES 999

Settings g_settings = {.hideReprints = true,
                       .playerName = "Player",
                       .autoStack = true,
                       .viewStacks = true,
                       .rollDice = true,
                       .showActions = true,
                       .overlap = 1,
                       .dieSides = 6}; // as in CGS, except that shaking does not roll dice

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

// --- Games ---

static int findGame(const char *game)
{
    for (int i = 0; i < SETTINGS_MAX_GAMES; i++)
        if (strcmp(g_settings.alwaysLoad[i], game) == 0)
            return i;
    return -1;
}

bool settingsAlwaysLoads(const char *game)
{
    return *game && findGame(game) >= 0;
}

void settingsSetAlwaysLoad(const char *game, bool always)
{
    int found = findGame(game), empty = findGame("");
    if (!always && *game && found >= 0)
        g_settings.alwaysLoad[found][0] = '\0';
    else if (always && found < 0 && empty >= 0)
        textCopy(g_settings.alwaysLoad[empty], GAME_ID, game, strlen(game));
}

// --- File ---

static struct {
    const char *name;
    bool *value;
} s_switches[] = {
    {"hideReprints", &g_settings.hideReprints}, {"autoStackCards", &g_settings.autoStack},
    {"doubleTapToViewStacks", &g_settings.viewStacks}, {"doubleTapToRollDice", &g_settings.rollDice},
    // Not "shakeToRollDice", which was saved as on before it was off by default
    {"shakeToRollAllDice", &g_settings.shakeDice}, {"showActionsMenu", &g_settings.showActions},
};
#define SWITCHES (int)(sizeof s_switches / sizeof *s_switches)

static struct {
    const char *name;
    int *value, low, high;
} s_numbers[] = {
    {"stackViewerOverlap", &g_settings.overlap, 0, 2},
    {"pieceDisplaySize", &g_settings.pieceSize, 0, 2},
    {"dieFaceCount", &g_settings.dieSides, 1, MAX_SIDES},
};
#define NUMBERS (int)(sizeof s_numbers / sizeof *s_numbers)

void settingsLoad(const char *path)
{
    textCopy(s_path, sizeof s_path, path, strlen(path));
    json_t *file = json_load_file(path, 0, NULL), *value;
    for (int i = 0; i < SWITCHES; i++)
        if (json_is_boolean(value = json_object_get(file, s_switches[i].name)))
            *s_switches[i].value = json_is_true(value);
    for (int i = 0; i < NUMBERS; i++) {
        json_int_t number = json_integer_value(value = json_object_get(file, s_numbers[i].name));
        if (json_is_integer(value) && number >= s_numbers[i].low && number <= s_numbers[i].high)
            *s_numbers[i].value = number;
    }
    const char *name = json_string_value(json_object_get(file, "playerName"));
    if (name && *name)
        textCopy(g_settings.playerName, sizeof g_settings.playerName, name, strlen(name));
    const char *selected = json_string_value(json_object_get(file, "selectedGame"));
    if (selected)
        textCopy(g_settings.selectedGame, sizeof g_settings.selectedGame, selected, strlen(selected));
    size_t i;
    json_array_foreach(json_object_get(file, "alwaysLoadStartDecks"), i, value)
        if (json_string_length(value) > 0)
            settingsSetAlwaysLoad(json_string_value(value), true);
    const char *language = json_string_value(json_object_get(file, "language"));
    settingsSetLanguage(language ? language : "");
    json_decref(file);
    s_saved = g_settings;
}

void settingsSave(void)
{
    if (memcmp(&s_saved, &g_settings, sizeof s_saved) == 0)
        return;
    json_t *file = json_object(), *games = json_array();
    json_object_set_new(file, "language", json_string(g_settings.language));
    json_object_set_new(file, "playerName", json_string(g_settings.playerName));
    if (g_settings.selectedGame[0])
        json_object_set_new(file, "selectedGame", json_string(g_settings.selectedGame));
    for (int i = 0; i < SWITCHES; i++)
        json_object_set_new(file, s_switches[i].name, json_boolean(*s_switches[i].value));
    for (int i = 0; i < NUMBERS; i++)
        json_object_set_new(file, s_numbers[i].name, json_integer(*s_numbers[i].value));
    for (int i = 0; i < SETTINGS_MAX_GAMES; i++)
        if (g_settings.alwaysLoad[i][0])
            json_array_append_new(games, json_string(g_settings.alwaysLoad[i]));
    json_object_set_new(file, "alwaysLoadStartDecks", games);
    if (file && json_dump_file(file, s_path, JSON_INDENT(2)) == 0)
        s_saved = g_settings;
    json_decref(file);
}
