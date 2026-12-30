// SPDX-License-Identifier: MIT

#include "filter.h"

#include "settings.h"
#include "text.h"
#include "ui.h"

#include <math.h>
#include <string.h>
#include <strings.h>

#define MAX_WIDGETS 512
#define HEADER_H 26
#define BUTTONS_Y 210
#define VIEW_H (BUTTONS_Y - HEADER_H)
#define MARGIN 8
#define LABEL_H 16
#define WIDGET_H 24
#define GAP 6
#define TEXT_SIZE 0.45f

typedef enum { NAME, ID, SET, TEXT, MINIMUM, MAXIMUM, BOOLEAN, CHOICE, REPRINTS, LANGUAGE } WidgetKind;

// A field to type in, or a button that is on or off.
typedef struct {
    WidgetKind kind;
    bool first; // of its property, so the label is above
    u16 property;
    u32 flag;         // of a choice; 0 or 1 for a boolean
    const char *text; // on a button
    float x, y, width;
} Widget;

static struct {
    const Game *game;
    Filters *filters;
    Widget widgets[MAX_WIDGETS];
    int count, focus;
    float height;
    Scroll scroll;
    bool asking; // whether to clear all filters
} s;

// --- Layout ---

static void startRow(void)
{
    s.height += GAP + LABEL_H;
}

static void addWidget(Widget widget, float x, float width)
{
    if (s.count == MAX_WIDGETS)
        return;
    widget.x = x;
    widget.y = s.height;
    widget.width = width;
    s.widgets[s.count++] = widget;
}

static void addField(WidgetKind kind, int property)
{
    startRow();
    addWidget((Widget){.kind = kind, .first = true, .property = property}, MARGIN, BOTTOM_W - 2 * MARGIN);
    s.height += WIDGET_H;
}

// Adds buttons from left to right, on as many lines as they need.
static void addButton(Widget widget, float *x)
{
    float width = fminf(textWidth(widget.text, TEXT_SIZE) + 16, BOTTOM_W - 2 * MARGIN);
    if (*x + width > BOTTOM_W - MARGIN) {
        *x = MARGIN;
        s.height += WIDGET_H + 4;
    }
    addWidget(widget, *x, width);
    *x += width + 4;
}

static void addProperty(int index)
{
    const GameProperty *property = &s.game->properties[index];
    float x = MARGIN;
    switch (property->type) {
    case PROPERTY_OBJECT: // not in packs
        return;
    case PROPERTY_TEXT:
        addField(TEXT, index);
        return;
    case PROPERTY_INTEGER: {
        float width = (BOTTOM_W - 2 * MARGIN - GAP) / 2;
        startRow();
        addWidget((Widget){.kind = MINIMUM, .first = true, .property = index}, MARGIN, width);
        addWidget((Widget){.kind = MAXIMUM, .property = index}, MARGIN + width + GAP, width);
        break;
    }
    case PROPERTY_BOOLEAN:
        startRow();
        addButton((Widget){.kind = BOOLEAN, .first = true, .property = index, .flag = 1, .text = "true"}, &x);
        addButton((Widget){.kind = BOOLEAN, .property = index, .flag = 0, .text = "false"}, &x);
        break;
    case PROPERTY_ENUM:
        if (property->choiceCount == 0)
            return;
        startRow();
        for (u32 i = 0; i < property->choiceCount; i++)
            addButton((Widget){.kind = CHOICE, .first = i == 0, .property = index, .flag = property->choices[i].flag,
                               .text = property->choices[i].display}, &x);
        break;
    }
    s.height += WIDGET_H;
}

// The English name of a language, which every font can show, or else its code.
static const char *languageName(const char *code)
{
    static const char *const names[][2] = {
        {"en", "English"}, {"es", "Spanish"}, {"fr", "French"},  {"de", "German"},     {"it", "Italian"},
        {"ja", "Japanese"}, {"ko", "Korean"},  {"nl", "Dutch"},   {"pt", "Portuguese"}, {"pt-BR", "Portuguese (Brazil)"},
        {"ru", "Russian"}, {"zh", "Chinese"}, {"zh-Hans", "Chinese (Simplified)"}, {"zh-Hant", "Chinese (Traditional)"},
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++)
        if (strcasecmp(names[i][0], code) == 0)
            return names[i][1];
    return code;
}

static const char *languageCode(const Widget *widget)
{
    const Pack *pack = &s.game->pack;
    return widget->first ? "" : packString(pack, pack->languages[widget->property].code);
}

void filterOpen(const Game *game, Filters *filters)
{
    s.game = game;
    s.filters = filters;
    s.focus = 0;
    s.scroll = (Scroll){0};
    s.asking = false;
    filterLayout();
}

void filterLayout(void)
{
    const Game *game = s.game;
    s.count = 0;
    s.height = 0;
    addField(NAME, 0);
    addField(ID, 0);
    addField(SET, 0);
    for (u32 i = 0; i < game->propertyCount; i++)
        addProperty(i);
    startRow();
    float x = MARGIN;
    addButton((Widget){.kind = REPRINTS, .first = true, .text = "Hide reprints"}, &x);
    s.height += WIDGET_H;
    if (game->pack.languageCount > 1) {
        startRow();
        x = MARGIN;
        addButton((Widget){.kind = LANGUAGE, .first = true, .text = "As the console"}, &x);
        for (u32 i = 0; i < game->pack.languageCount; i++) {
            const char *code = packString(&game->pack, game->pack.languages[i].code);
            addButton((Widget){.kind = LANGUAGE, .property = i, .text = languageName(code)}, &x);
        }
        s.height += WIDGET_H;
    }
    s.height += GAP;
    if (s.focus >= s.count)
        s.focus = 0;
}

// --- Values ---

static const char *propertyName(const Widget *widget)
{
    return s.game->properties[widget->property].name;
}

static TermKind termKind(const Widget *widget)
{
    switch (widget->kind) {
    case MINIMUM:
        return TERM_MINIMUM;
    case MAXIMUM:
        return TERM_MAXIMUM;
    case BOOLEAN:
        return TERM_BOOLEAN;
    case CHOICE:
        return TERM_ENUM;
    default:
        return TERM_TEXT;
    }
}

static const Term *term(const Widget *widget)
{
    return filtersFind(s.filters, termKind(widget), propertyName(widget));
}

static bool isButton(const Widget *widget)
{
    return widget->kind == BOOLEAN || widget->kind == CHOICE || widget->kind == REPRINTS || widget->kind == LANGUAGE;
}

static bool isOn(const Widget *widget)
{
    if (widget->kind == REPRINTS)
        return g_settings.hideReprints;
    if (widget->kind == LANGUAGE)
        return strcasecmp(g_settings.language, languageCode(widget)) == 0;
    const Term *found = term(widget);
    if (widget->kind == BOOLEAN)
        return found && (u32)found->number == widget->flag;
    return found && ((u32)found->number & widget->flag);
}

static void toggle(const Widget *widget)
{
    if (widget->kind == REPRINTS) {
        g_settings.hideReprints = !g_settings.hideReprints;
        return;
    }
    bool on = !isOn(widget);
    TermKind kind = termKind(widget);
    Term *changed = filtersAdd(s.filters, kind, propertyName(widget));
    if (!changed)
        return;
    if (widget->kind == CHOICE)
        changed->number = (s32)(on ? (u32)changed->number | widget->flag : (u32)changed->number & ~widget->flag);
    else
        changed->number = widget->flag;
    if (widget->kind == CHOICE ? changed->number == 0 : !on)
        filtersRemove(s.filters, kind, propertyName(widget));
}

// Where the name, id or set of the filters is, or NULL for a property.
static char *fixedText(const Widget *widget, size_t *size)
{
    switch (widget->kind) {
    case NAME:
        *size = sizeof s.filters->name;
        return s.filters->name;
    case ID:
        *size = sizeof s.filters->id;
        return s.filters->id;
    case SET:
        *size = sizeof s.filters->set;
        return s.filters->set;
    default:
        return NULL;
    }
}

static bool isNumber(const Widget *widget)
{
    return widget->kind == MINIMUM || widget->kind == MAXIMUM;
}

static void fieldText(const Widget *widget, char *out, size_t size)
{
    size_t ignored;
    const char *fixed = fixedText(widget, &ignored);
    const Term *found = fixed ? NULL : term(widget);
    if (found && isNumber(widget))
        snprintf(out, size, "%ld", (long)found->number);
    else
        snprintf(out, size, "%s", fixed ? fixed : found ? found->text : "");
}

static void placeholder(const Widget *widget, char *out, size_t size)
{
    static const char *const fixed[] = {[NAME] = "Enter Name...", [ID] = "Enter Id...", [SET] = "Enter Set Code..."};
    if (widget->kind <= SET)
        snprintf(out, size, "%s", fixed[widget->kind]);
    else if (isNumber(widget))
        snprintf(out, size, "%s", widget->kind == MINIMUM ? "Min" : "Max");
    else
        snprintf(out, size, "Enter %s...", s.game->properties[widget->property].display);
}

static void edit(const Widget *widget)
{
    char text[sizeof s.filters->name], hint[GAME_TEXT + 16];
    fieldText(widget, text, sizeof text);
    placeholder(widget, hint, sizeof hint);
    size_t size = SEARCH_TEXT;
    char *fixed = fixedText(widget, &size);
    if (!inputText(hint, text, size, isNumber(widget)))
        return;
    if (fixed) {
        textCopy(fixed, size, text, strlen(text));
        return;
    }
    s32 number = 0;
    TermKind kind = termKind(widget);
    if (isNumber(widget) ? !textInteger(text, strlen(text), &number) : !text[0]) {
        filtersRemove(s.filters, kind, propertyName(widget));
        return;
    }
    Term *changed = filtersAdd(s.filters, kind, propertyName(widget));
    if (changed) {
        changed->number = number;
        if (!isNumber(widget))
            textCopy(changed->text, sizeof changed->text, text, strlen(text));
    }
}

// --- Input ---

static FilterResult activate(int index)
{
    s.focus = index;
    if (s.widgets[index].kind == LANGUAGE) {
        settingsSetLanguage(languageCode(&s.widgets[index]));
        return FILTER_LANGUAGE;
    }
    if (isButton(&s.widgets[index]))
        toggle(&s.widgets[index]);
    else
        edit(&s.widgets[index]);
    return FILTER_OPEN;
}

// Moves to the nearest widget on the next line in a direction.
static void moveVertically(int direction)
{
    const Widget *from = &s.widgets[s.focus];
    int best = -1;
    float bestScore = 0;
    for (int i = 0; i < s.count; i++) {
        const Widget *to = &s.widgets[i];
        float down = (to->y - from->y) * direction;
        if (down <= 0)
            continue;
        float score = down * 1000 + fabsf(to->x + to->width / 2 - from->x - from->width / 2);
        if (best < 0 || score < bestScore) {
            best = i;
            bestScore = score;
        }
    }
    if (best >= 0)
        s.focus = best;
}

static void clear(void)
{
    memset(s.filters, 0, sizeof *s.filters);
}

static FilterResult updateQuestion(const Input *input)
{
    static bool touching;
    if (input->down & KEY_TOUCH) {
        touching = true;
        s.scroll.startX = input->touch.px;
        s.scroll.startY = input->touch.py;
    }
    bool tapped = touching && !(input->held & KEY_TOUCH);
    if (tapped)
        touching = false;
    bool onButtons = tapped && s.scroll.startY >= 124 && s.scroll.startY < 156;
    bool yes = (input->down & KEY_A) || (onButtons && s.scroll.startX >= 164 && s.scroll.startX < 280);
    bool no = (input->down & KEY_B) || (onButtons && s.scroll.startX >= 40 && s.scroll.startX < 156);
    if (yes)
        clear();
    if (yes || no)
        s.asking = false;
    return FILTER_OPEN;
}

FilterResult filterUpdate(const Input *input)
{
    if (s.asking)
        return updateQuestion(input);
    if (input->down & KEY_B)
        return FILTER_CLOSED;
    if (input->down & KEY_START)
        return FILTER_SEARCH;
    if (input->down & KEY_X) {
        s.asking = true;
        s.scroll.touching = false;
        return FILTER_OPEN;
    }

    int before = s.focus;
    if ((input->repeat & KEY_DRIGHT) && s.focus + 1 < s.count)
        s.focus++;
    if ((input->repeat & KEY_DLEFT) && s.focus > 0)
        s.focus--;
    if (input->repeat & KEY_DDOWN)
        moveVertically(1);
    if (input->repeat & KEY_DUP)
        moveVertically(-1);
    if (s.focus != before)
        scrollShow(&s.scroll, s.widgets[s.focus].y - LABEL_H - GAP, WIDGET_H + LABEL_H + 2 * GAP, VIEW_H);
    if (input->circle.dy > 20 || input->circle.dy < -20)
        s.scroll.position -= input->circle.dy / 20.0f;
    if (input->down & KEY_A) {
        return activate(s.focus);
    }

    if (!scrollTouch(&s.scroll, input, s.height - VIEW_H))
        return FILTER_OPEN;
    int x = s.scroll.startX, y = s.scroll.startY;
    if (y < HEADER_H)
        return x >= BOTTOM_W - 40 ? FILTER_CLOSED : FILTER_OPEN;
    if (y >= BUTTONS_Y) {
        if (x >= BOTTOM_W / 2)
            return FILTER_SEARCH;
        s.asking = true;
        return FILTER_OPEN;
    }
    float contentY = y - HEADER_H + s.scroll.position;
    for (int i = 0; i < s.count; i++) {
        const Widget *widget = &s.widgets[i];
        if (x >= widget->x && x < widget->x + widget->width && contentY >= widget->y &&
            contentY < widget->y + WIDGET_H)
            return activate(i);
    }
    return FILTER_OPEN;
}

// --- Drawing ---

static void drawLabel(const Widget *widget, float y)
{
    char label[GAME_TEXT + 1];
    if (widget->kind == NAME || widget->kind == ID || widget->kind == SET || widget->kind >= REPRINTS) {
        static const char *const fixed[] = {[NAME] = "Name", [ID] = "Id", [SET] = "Set Code", [REPRINTS] = "Reprints",
                                            [LANGUAGE] = "Language of the game"};
        snprintf(label, sizeof label, "%s", fixed[widget->kind]);
    } else {
        const GameProperty *property = &s.game->properties[widget->property];
        const char *last = strrchr(property->name, '.');
        // Inside an object, a name alone may say too little.
        const char *name = last && strcmp(property->display, last + 1) == 0 ? property->name : property->display;
        bool ask = widget->kind == BOOLEAN && strcmp(property->display, property->name) == 0;
        snprintf(label, sizeof label, "%s%s", name, ask ? "?" : "");
    }
    drawTextFit(label, MARGIN, y - LABEL_H / 2, TEXT_SIZE, CLR_GOLD, BOTTOM_W - 2 * MARGIN);
}

static void drawWidget(const Widget *widget, bool focused)
{
    float x = widget->x, y = floorf(HEADER_H + widget->y - s.scroll.position), width = widget->width;
    if (y >= BUTTONS_Y + LABEL_H || y + WIDGET_H <= HEADER_H)
        return;
    if (widget->first)
        drawLabel(widget, y);
    if (focused)
        C2D_DrawRectSolid(x - 2, y - 2, 0.5f, width + 4, WIDGET_H + 4, CLR_SELECTED);
    float centerY = y + WIDGET_H / 2;
    if (isButton(widget)) {
        bool on = isOn(widget);
        C2D_DrawRectSolid(x, y, 0.5f, width, WIDGET_H, on ? CLR_GOLD : CLR_GOLD_DARK);
        C2D_DrawRectSolid(x + 1, y + 1, 0.5f, width - 2, WIDGET_H - 2, on ? CLR_GOLD : CLR_MAROON_DARK);
        drawTextFit(widget->text, x + 8, centerY, TEXT_SIZE, on ? CLR_MAROON : CLR_TEXT, width - 12);
        return;
    }
    char text[sizeof s.filters->name];
    C2D_DrawRectSolid(x, y, 0.5f, width, WIDGET_H, CLR_FIELD);
    fieldText(widget, text, sizeof text);
    bool empty = !text[0];
    if (empty)
        placeholder(widget, text, sizeof text);
    drawTextFit(text, x + 6, centerY, TEXT_SIZE, empty ? CLR_PLACEHOLDER : CLR_FIELD_TEXT, width - 12);
}

void filterDrawBottom(void)
{
    drawBackground(BOTTOM_W, 0, SCREEN_H);
    for (int i = 0; i < s.count; i++)
        if (i != s.focus)
            drawWidget(&s.widgets[i], false);
    drawWidget(&s.widgets[s.focus], true);

    float hidden = s.height - VIEW_H;
    if (hidden > 0) {
        float bar = VIEW_H * VIEW_H / s.height;
        C2D_DrawRectSolid(BOTTOM_W - 3, HEADER_H + (VIEW_H - bar) * s.scroll.position / hidden, 0.5f, 3, bar,
                          CLR_MAROON);
    }

    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, HEADER_H, CLR_PANEL);
    C2D_DrawRectSolid(0, HEADER_H - 1, 0.5f, BOTTOM_W, 1, CLR_GOLD_DARK);
    drawTextCentered("Filter Cards", BOTTOM_W / 2, HEADER_H / 2, 0.55f, CLR_GOLD);
    drawButton("X", BOTTOM_W - 34, 2, 32, HEADER_H - 5, false);
    C2D_DrawRectSolid(0, BUTTONS_Y, 0.5f, BOTTOM_W, SCREEN_H - BUTTONS_Y, CLR_PANEL);
    drawButton("X: Clear", 2, BUTTONS_Y + 2, BOTTOM_W / 2 - 3, SCREEN_H - BUTTONS_Y - 4, false);
    drawButton("START: Search", BOTTOM_W / 2 + 1, BUTTONS_Y + 2, BOTTOM_W / 2 - 3, SCREEN_H - BUTTONS_Y - 4, false);

    if (!s.asking)
        return;
    C2D_DrawRectSolid(0, 0, 0.5f, BOTTOM_W, SCREEN_H, C2D_Color32(0, 0, 0, 0xA0));
    C2D_DrawRectSolid(30, 74, 0.5f, 260, 92, CLR_GOLD_DARK);
    C2D_DrawRectSolid(31, 75, 0.5f, 258, 90, CLR_PANEL);
    drawTextCentered("Clear all search filters?", BOTTOM_W / 2, 98, 0.55f, CLR_TEXT);
    drawButton("B: No", 40, 124, 116, 32, false);
    drawButton("A: Yes", 164, 124, 116, 32, false);
}

void filterDrawTop(void)
{
    char query[SEARCH_QUERY];
    filtersFormat(s.filters, query, sizeof query);
    drawBackground(TOP_W, 0, SCREEN_H);
    float y = drawText(s.game->name, 20, 16, 0.7f, CLR_GOLD, TOP_W - 40) + 12;
    drawText(query[0] ? query : "No filters: all cards are shown.", 20, y, 0.55f, CLR_TEXT, TOP_W - 40);
    if (!settingsHasFont())
        drawText("This console has no font for that language.", 20, 190, 0.5f, CLR_SELECTED, 0);
    C2D_DrawRectSolid(0, 214, 0.5f, TOP_W, SCREEN_H - 214, CLR_PANEL);
    drawTextCentered("A: change   X: clear   START: search   B: close", TOP_W / 2, 227, 0.45f, CLR_GOLD_DARK);
}
