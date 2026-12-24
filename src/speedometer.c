// VI Speedometer : compteur de vitesse dans sa propre fenêtre transparente, sans hook DirectX.
#include <windows.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <gdiplus.h>
#include "vise.h"
#include "atlas_link.h"
#include "pad.h"
#ifndef PAD_STATE
#define PAD_STATE(now) pad_state(now)
#endif

#define VERSION "1.1.2"
// Fonctions du jeu, relevées dans VISE 0.8.0 à 0.9.7 (jeu 1.0.2.1). Une entité occupe deux cases.
#define PLAYER_PED_ID 0x6471F11FF69D8A77ULL
#define VEHICLE_USED  0xE5D157829F6B52FEULL
#define ENTITY_EXISTS 0xD1F0E9882BD42914ULL
#define ENTITY_SPEED  0x5ACC207E04945AEFULL // m/s
#define ENGINE_RPM    0xC69FD0AC27EBDCDCULL // nommée GET_VEHICLE_ENVEFF_SCALE, rend le régime en 1.0.2.1
#define DISABLE_CONTROL 0xF863094301664992ULL // groupe, nom de la commande, oui ; vaut pour un tick
#define PAUSE_STATE   0x720E1FEEB8C2F549ULL // _GET_PAUSE_STATE_FLAGS : oui ou non, dans l'octet bas
#define RPM_MAX 9000

static const vise_host_api_v1 *host;
static vise_handle_t ticking, listening;
static HANDLE worker, stopping;
// Écrits par le fil de script, lus par le fil d'affichage.
static volatile LONG driving, pace, rpm = -1, ticked, paused, mapped; // pace en mm/s ; paused : menu pause ; mapped : dernier signe de la carte ouverte
// Message du fil d'affichage, écrit dans vise.log par le fil de script.
static char note[160]; static volatile LONG noted;
static double slowest, total; static unsigned frames, lost; // lost : ticks de suite sans réponse du jeu

// Réglages : écrits par le fil d'affichage seulement.
// Les lignes du menu d'abord ; PLACE et RESET sont des actions, POS_X et POS_Y des réglages sans ligne.
enum { SHOWN, THEME, SIZE_, UNIT, ENGINE, COLOUR, BACK, LANGUAGE, PLACE, RESET, ROWS, POS_X = PLACE, POS_Y, OPTIONS };
// Textes : français puis anglais. Les journaux sont en anglais, pour les rapports de bugs.
static const struct { const wchar_t *label[2]; const char *key; int min, max, step, start; } rows[OPTIONS] = {
    {{L"Compteur", L"Speedometer"}, "Afficher", 0, 1, 1, 1},
    {{L"Thème", L"Theme"}, "Theme", 0, 4, 1, 0},
    {{L"Taille", L"Size"}, "Taille", 50, 200, 5, 100},
    {{L"Unité", L"Unit"}, "Unite", 0, 1, 1, 0},
    {{L"Régime moteur", L"Engine RPM"}, "Regime", 0, 1, 1, 1},
    {{L"Couleur", L"Colour"}, "Couleur", 0, 6, 1, 0},
    {{L"Opacité du fond", L"Background opacity"}, "Fond", 0, 100, 5, 80},
    {{L"Langue", L"Language"}, "Langue", 0, 1, 1, 0}, // au départ, celle de Windows
    {{NULL}, "PositionX", 0, 10000, 1, 10000}, // en dix-millièmes de la place libre
    {{NULL}, "PositionY", 0, 10000, 1, 10000},
};
static const struct { const wchar_t *name[2]; ARGB ink; } colours[] = {
    {{L"Turquoise", L"Turquoise"}, 0xFF2FD6C3}, {{L"Rose", L"Pink"}, 0xFFFF4FA3}, {{L"Orange", L"Orange"}, 0xFFFF9A3C}, {{L"Bleu", L"Blue"}, 0xFF4DA3FF},
    {{L"Violet", L"Purple"}, 0xFFA77BFF}, {{L"Vert", L"Green"}, 0xFF6FE07A}, {{L"Blanc", L"White"}, 0xFFF6F9FF},
};
// Taille des dessins en pixels, pour un écran de 1080 lignes et un réglage de 100 %.
static const struct { const wchar_t *name[2]; int wide, high; } themes[] = {
    {{L"Cadran", L"Dial"}, 194, 194}, {{L"Horizon", L"Horizon"}, 180, 180}, {{L"Fusion", L"Fusion"}, 252, 104}, {{L"Sport", L"Sport"}, 252, 142}, {{L"Original", L"Original"}, 196, 94},
};
#define THEMES ((int)(sizeof themes / sizeof *themes))
#define COLOURS ((int)(sizeof colours / sizeof *colours))
static int opt[OPTIONS], menu_open, selected;
static int placing, home_x, home_y; static LONG dx, dy, moves; // placement en cours, position à rendre si annulé
static wchar_t ini[MAX_PATH];
// Clavier du jeu : le pont de VISE oublie la demande à chaque tick, on la renouvelle tant que menu_at est récent.
static void (*block)(uint32_t);
static volatile LONG menu_at;
// Atlas Menu, depuis son propre fil : appuis en attente par ligne, et dernière fois qu'il a lu nos lignes.
static volatile LONG asked[ROWS], watched;
static int guided; // placement lancé par Atlas Menu : aucun menu à rouvrir ensuite

#define T(fr, en) (opt[LANGUAGE] ? L##en : L##fr)
static void defaults(void) {
    for (int i = 0; i < OPTIONS; i++) opt[i] = rows[i].start;
    opt[LANGUAGE] = PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_FRENCH;
}
// Vrai aussi si l'autre fil vient d'écrire une heure plus récente que la nôtre.
static int recent(LONG then, int ms) { return (int)(GetTickCount() - (DWORD)then) < ms; }
static void load(HMODULE self) {
    DWORD n = GetModuleFileNameW(self, ini, MAX_PATH);
    defaults();
    if (n < 4 || n >= MAX_PATH) { ini[0] = 0; return; }
    wcscpy(ini + n - 4, L".ini");
    for (int i = 0; i < OPTIONS; i++) {
        wchar_t key[24]; swprintf(key, 24, L"%hs", rows[i].key);
        int v = (int)GetPrivateProfileIntW(L"VI Speedometer", key, opt[i], ini);
        if (v >= rows[i].min && v <= rows[i].max) opt[i] = v;
    }
}
static int store(void) { // fichier à côté puis remplacement : jamais de réglages à moitié écrits
    char t[512]; wchar_t part[MAX_PATH + 4]; DWORD done = 0; int n = snprintf(t, sizeof t, "[VI Speedometer]\r\n");
    for (int i = 0; i < OPTIONS; i++) n += snprintf(t + n, sizeof t - (size_t)n, "%s=%d\r\n", rows[i].key, opt[i]);
    if (!ini[0]) return 0;
    swprintf(part, MAX_PATH + 4, L"%ls.tmp", ini);
    HANDLE f = CreateFileW(part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    int ok = WriteFile(f, t, (DWORD)n, &done, NULL) && done == (DWORD)n;
    CloseHandle(f);
    return ok && MoveFileExW(part, ini, MOVEFILE_REPLACE_EXISTING);
}
static int change(int row, int way, int repeat) { // 1 si un réglage a changé
    if (row >= PLACE) return 0;
    int turn = rows[row].step == 1 && rows[row].max < 10, v = opt[row] + way * rows[row].step; // choix qui tournent en boucle
    if (turn && repeat) return 0;
    if (v < rows[row].min) v = turn ? rows[row].max : rows[row].min;
    if (v > rows[row].max) v = turn ? rows[row].min : rows[row].max;
    if (v == opt[row]) return 0;
    opt[row] = v;
    return 1;
}
static int speed_shown(LONG mm) { return (int)lroundf(fminf((float)mm * (opt[UNIT] ? 0.00223694f : 0.0036f), 999)); }

static void say(const char *m) { host->log(host->ctx, VISE_LOG_INFO, (vise_str_view_t){m, strlen(m)}); }

static int native(uint64_t hash, const uint64_t *args, uint32_t count, uint64_t out[2]) {
    vise_native_ctx_v1 c = {.size = sizeof c, .arg_count = count};
    if (count) memcpy(c.args, args, count * sizeof *args);
    if (host->invoke_native(host->ctx, hash, &c) != VISE_OK || !c.return_count) return 0;
    memcpy(out, c.returns, 2 * sizeof *out);
    return 1;
}
static int number(uint64_t hash, const uint64_t *entity, float *out) {
    uint64_t r[2];
    if (!native(hash, entity, 2, r)) return 0;
    memcpy(out, r, sizeof *out);
    return isfinite(*out) && *out >= 0;
}
static void freeze_camera(void) { // le jeu ignore INPUT_LOOK_LR et INPUT_LOOK_UD jusqu'au prochain tick
    static const uint64_t look[] = {0xA987235F, 0xD2047988}; static int told;
    for (int i = 0; i < 2; i++) {
        vise_native_ctx_v1 c = {.size = sizeof c, .arg_count = 3, .args = {0, look[i], 1}};
        if (host->invoke_native(host->ctx, DISABLE_CONTROL, &c) != VISE_OK && !told) { told = 1; say("[VI_Speedometer] camera not frozen: VISE refused the control"); }
    }
}
static void VISE_CALL map_open(void *user, vise_str_view_t name, vise_str_view_t payload) { (void)user; (void)name; (void)payload; mapped = (LONG)GetTickCount(); } // répété par la carte tant qu'elle est ouverte
static void VISE_CALL tick(void *user, double dt) {
    (void)user; (void)dt;
    uint64_t who[3] = {0}, car[2], there[2]; float v, r;
    int answers = native(PLAYER_PED_ID, NULL, 0, who);
    int seated = answers && (who[0] || who[1]) && native(VEHICLE_USED, who, 3, car) &&
        (car[0] || car[1]) && native(ENTITY_EXISTS, car, 2, there) && (there[0] & 0xff);
    int ok = seated && number(ENTITY_SPEED, car, &v);
    lost = answers && (!seated || ok) ? 0 : lost + 1;
    if (lost == 1800) say("[VI_Speedometer] the game functions do not answer: this game build may not be supported");
    if (ok) {
        pace = (LONG)lroundf(fminf(v, 1000) * 1000);
        rpm = number(ENGINE_RPM, car, &r) ? (LONG)fminf(r, 30000) : -1;
    }
    uint64_t halt[2]; int now_paused = native(PAUSE_STATE, NULL, 0, halt) && (halt[0] & 0xff);
    if (now_paused != paused) say(now_paused ? "[VI_Speedometer] game paused" : "[VI_Speedometer] game running");
    paused = now_paused;
    ticked = (LONG)GetTickCount();
    driving = ok;
    if (recent(menu_at, 250)) {
        HMODULE vh = block ? NULL : GetModuleHandleW(L"ViceHook.dll"); // le pont de VISE seulement, pas un autre ViceHook
        if (vh && GetProcAddress(vh, "vise_compat_vicehook_get_stats")) block = (void (*)(uint32_t))(void *)GetProcAddress(vh, "blockGameInput");
        if (block) block(placing ? 1 | 4 : 1); // 1 = clavier, 4 = clics et molette
        if (placing) freeze_camera();
    }
    if (noted) { say(note); noted = 0; }
}

typedef struct { GpGraphics *g; GpFontFamily *family; GpStringFormat *line; GpSolidFill *ink; } pencil;
static void lift(pencil *p) {
    if (p->ink) GdipDeleteBrush((GpBrush *)p->ink);
    if (p->line) GdipDeleteStringFormat(p->line);
    if (p->family) GdipDeleteFontFamily(p->family);
    if (p->g) GdipDeleteGraphics(p->g);
}
static int take(pencil *p, GpBitmap *image) {
    *p = (pencil){0};
    if (GdipGetImageGraphicsContext((GpImage *)image, &p->g) ||
        (GdipCreateFontFamilyFromName(L"Segoe UI", NULL, &p->family) && GdipGetGenericFontFamilySansSerif(&p->family)) ||
        GdipCreateStringFormat(StringFormatFlagsNoWrap, LANG_NEUTRAL, &p->line) || GdipCreateSolidFill(0, &p->ink)) return 0;
    GdipSetSmoothingMode(p->g, SmoothingModeAntiAlias);
    GdipSetTextRenderingHint(p->g, TextRenderingHintAntiAlias);
    GdipGraphicsClear(p->g, 0);
    return 1;
}
static GpBrush *dip(pencil *p, ARGB c) { GdipSetSolidFillColor(p->ink, c); return (GpBrush *)p->ink; }
static void text(pencil *p, ARGB c, const wchar_t *s, float size, float x, float y, float width, StringAlignment side) {
    GpFont *f = NULL; RectF at = {x, y, width, size * 1.4f};
    if (GdipCreateFont(p->family, size, FontStyleBold, UnitPixel, &f)) return;
    GdipSetStringFormatAlign(p->line, side);
    float d = fmaxf(size * 0.05f, 1); RectF under = {x + d, y + d, width, size * 1.4f}; // ombre : lisible même sans fond
    GdipDrawString(p->g, s, -1, f, &under, p->line, dip(p, 0xC0000000));
    GdipDrawString(p->g, s, -1, f, &at, p->line, dip(p, c));
    GdipDeleteFont(f);
}
static void arc(pencil *k, ARGB colour, float size, float part) {
    GpPen *p = NULL; float in = size * 0.09f;
    if (GdipCreatePen1(colour, size * 0.045f, UnitPixel, &p)) return;
    GdipSetPenLineCap197819(p, LineCapRound, LineCapRound, DashCapFlat);
    GdipDrawArc(k->g, p, in, in, size - 2 * in, size - 2 * in, 135, 270 * part);
    GdipDeletePen(p);
}
#define INK  0xFFF6F9FF
#define SOFT 0xFF9FB0C8
#define RED  0xFFFF5C5C
#define GOLD 0xFFFFC648
static void box(pencil *p, ARGB c, float x, float y, float w, float h, float round) {
    GpPath *path = NULL; float d = round * 2;
    if (GdipCreatePath(FillModeAlternate, &path)) return;
    GdipAddPathArc(path, x, y, d, d, 180, 90); GdipAddPathArc(path, x + w - d, y, d, d, 270, 90);
    GdipAddPathArc(path, x + w - d, y + h - d, d, d, 0, 90); GdipAddPathArc(path, x, y + h - d, d, d, 90, 90);
    GdipClosePathFigure(path); GdipFillPath(p->g, dip(p, c), path);
    GdipDeletePath(path);
}
static ARGB blend(ARGB from, ARGB to, float t) {
    ARGB c = 0xFF000000;
    for (int i = 0; i < 24; i += 8) { float f = (float)(from >> i & 255); c |= (ARGB)(f + ((float)(to >> i & 255) - f) * t) << i; }
    return c;
}
static ARGB led(int i, int count, float part) { // de la couleur choisie au violet, puis rouge
    float t = i / (float)(count - 1);
    if (i >= (int)lroundf(part * count)) return 0xB0303E56;
    return t > 0.85f ? RED : blend(colours[opt[COLOUR]].ink, 0xFFAB68FF, t);
}
static void leds(pencil *p, float cx, float cy, float r, float length, float thick, int count, float start, float sweep, float part) {
    for (int i = 0; i < count; i++) {
        GpPen *pen = NULL; float a = start + sweep * i / (count - 1), c = cosf(a), n = sinf(a);
        if (GdipCreatePen1(led(i, count, part), thick, UnitPixel, &pen)) return;
        GdipDrawLine(p->g, pen, cx + (r - length) * c, cy + (r - length) * n, cx + r * c, cy + r * n);
        GdipDeletePen(pen);
    }
}
static int paint(GpBitmap *image, float u, LONG mm, int engine) {
    pencil p; wchar_t n[24], r[24] = L""; int ok = take(&p, image);
    if (ok) {
        const wchar_t *unit = opt[UNIT] ? L"MPH" : L"KM/H";
        ARGB back = (ARGB)(opt[BACK] * 255 / 100) << 24 | 0x0E1522, accent = colours[opt[COLOUR]].ink;
        float fast = fminf((float)mm * 0.0036f / 300, 1), rev = fminf((float)engine / RPM_MAX, 1);
        float part = engine < 0 ? fast : rev; // sans régime, la jauge suit la vitesse
        float w = themes[opt[THEME]].wide * u, h = themes[opt[THEME]].high * u;
        swprintf(n, 24, L"%d", speed_shown(mm));
        if (engine >= 0) swprintf(r, 24, T("%d tr/min", "%d RPM"), engine);
        switch (opt[THEME]) {
        case 1: // Horizon
            GdipFillEllipse(p.g, dip(&p, back), 1, 1, w - 3, h - 3);
            leds(&p, w / 2, h / 2, 80 * u, 11 * u, 3.2f * u, 41, 2.36f, 4.71f, part);
            text(&p, INK, n, 50 * u, 0, 50 * u, w, StringAlignmentCenter);
            text(&p, accent, unit, 14 * u, 0, 110 * u, w, StringAlignmentCenter);
            text(&p, INK, r, 11 * u, 0, 134 * u, w, StringAlignmentCenter);
            break;
        case 2: // Fusion
            box(&p, back, 0, 0, w - 1, h - 1, 12 * u);
            box(&p, accent, 6 * u, 14 * u, 3 * u, h - 28 * u, 1.4f * u);
            text(&p, INK, n, 46 * u, 10 * u, 8 * u, 104 * u, StringAlignmentFar);
            text(&p, accent, unit, 14 * u, 112 * u, 41 * u, 60 * u, StringAlignmentNear);
            text(&p, INK, r, 12 * u, 130 * u, 13 * u, 110 * u, StringAlignmentFar);
            for (int i = 0; i < 24; i++) box(&p, led(i, 24, part), (18 + i * 9.3f) * u, 79 * u, 7 * u, 10 * u, 1.5f * u);
            break;
        case 3: // Sport
            box(&p, back, 0, 0, w - 1, h - 1, 16 * u);
            leds(&p, w / 2, 116 * u, 106 * u, 14 * u, 5.5f * u, 33, 3.34f, 2.74f, part);
            text(&p, INK, n, 52 * u, 0, 34 * u, w, StringAlignmentCenter);
            text(&p, accent, unit, 14 * u, 0, 96 * u, w, StringAlignmentCenter);
            text(&p, INK, r, 12 * u, 0, 117 * u, w, StringAlignmentCenter);
            break;
        case 4: { // Original : le compteur de VISE
            float in = 14 * u, bar = w - 2 * in;
            GdipFillRectangle(p.g, dip(&p, back), 0, 0, w, h);
            GdipFillRectangle(p.g, dip(&p, accent), 0, 0, w, 2 * u);
            text(&p, SOFT, T("VITESSE", "SPEED"), 9 * u, in - 2 * u, 8 * u, 80 * u, StringAlignmentNear);
            text(&p, rev > 0.85f ? RED : rev > 0.65f ? GOLD : accent, r, 10 * u, 80 * u, 7 * u, w - 80 * u - in, StringAlignmentFar);
            text(&p, INK, n, 38 * u, 0, 17 * u, w - 56 * u, StringAlignmentFar);
            text(&p, accent, unit, 13 * u, w - 56 * u, 44 * u, 56 * u, StringAlignmentNear);
            GdipFillRectangle(p.g, dip(&p, 0x60000000), in, 73 * u, bar, 5 * u);
            GdipFillRectangle(p.g, dip(&p, fast > 0.78f ? RED : fast > 0.5f ? GOLD : accent), in, 73 * u, bar * fast, 5 * u);
            if (engine >= 0) {
                GdipFillRectangle(p.g, dip(&p, 0x60000000), in, 82 * u, bar, 3 * u);
                GdipFillRectangle(p.g, dip(&p, rev > 0.85f ? RED : rev > 0.65f ? GOLD : accent), in, 82 * u, bar * rev, 3 * u);
            }
            break;
        }
        default: // Cadran
            GdipFillEllipse(p.g, dip(&p, back), 1, 1, w - 3, w - 3);
            arc(&p, 0x60000000, w, 1);
            arc(&p, 0x38FFFFFF, w, 1);
            if (part > 0.005f) arc(&p, part > 0.85f ? RED : accent, w, part);
            text(&p, INK, n, w * 0.29f, 0, w * 0.29f, w, StringAlignmentCenter);
            text(&p, INK, unit, w * 0.085f, 0, w * 0.64f, w, StringAlignmentCenter);
            text(&p, INK, r, w * 0.06f, 0, w * 0.77f, w, StringAlignmentCenter);
        }
    }
    lift(&p);
    return ok;
}
// Rapproche la valeur dessinée de la valeur lue (30 fois par seconde), sans dépendre du nombre d'images. Négatif = inconnu.
static float ease(float from, float to, float ms, float close) {
    if (from < 0 || to < 0) return to;
    from += (to - from) * (1 - expf(-ms / 60));
    return fabsf(to - from) < close ? to : from;
}
#define MENU_W 440
#define MENU_ROW 36
#define MENU_H (62 + ROWS * MENU_ROW + 44)
static void value(int row, int en, wchar_t *out) {
    int v = opt[row];
    if (row >= PLACE) wcscpy(out, en ? L"Enter" : L"Entrée");
    else if (row == THEME) wcscpy(out, themes[v].name[en]);
    else if (row == COLOUR) wcscpy(out, colours[v].name[en]);
    else if (row == LANGUAGE) wcscpy(out, v ? L"English" : L"Français");
    else if (row == UNIT) wcscpy(out, v ? L"MPH" : L"KM/H");
    else if (rows[row].max == 1) wcscpy(out, v ? (en ? L"Yes" : L"Oui") : en ? L"No" : L"Non");
    else swprintf(out, 24, L"%d %%", v);
}
static const wchar_t *label_of(int row, int en) {
    return row == PLACE ? (en ? L"Move the speedometer" : L"Déplacer le compteur") : row == RESET ? (en ? L"Default settings" : L"Réglages de départ") : rows[row].label[en];
}
static int paint_menu(GpBitmap *image, float u) { // u = 1 pour un écran de 1080 lignes
    pencil p; wchar_t t[24], v[32]; ARGB accent = colours[opt[COLOUR]].ink; int ok = take(&p, image);
    if (ok) {
        GdipFillRectangle(p.g, dip(&p, 0xEB0E1522), 0, 0, MENU_W * u, MENU_H * u);
        GdipFillRectangle(p.g, dip(&p, accent), 0, 0, MENU_W * u, 3 * u);
        text(&p, INK, L"VI Speedometer", 22 * u, 18 * u, 16 * u, 300 * u, StringAlignmentNear);
        for (int i = 0; i < ROWS; i++) {
            float y = (62 + i * MENU_ROW) * u; ARGB c = i == selected ? INK : 0xFFC3CEE0;
            if (i == selected) {
                GdipFillRectangle(p.g, dip(&p, 0x24FFFFFF), 8 * u, y, (MENU_W - 16) * u, (MENU_ROW - 2) * u);
                GdipFillRectangle(p.g, dip(&p, accent), 8 * u, y, 4 * u, (MENU_ROW - 2) * u);
            }
            value(i, opt[LANGUAGE], t);
            swprintf(v, 32, i == selected && i < PLACE ? L"<  %ls  >" : L"%ls", t);
            text(&p, c, label_of(i, opt[LANGUAGE]), 16 * u, 22 * u, y + 6 * u, 250 * u, StringAlignmentNear);
            text(&p, i == selected ? accent : c, v, 16 * u, 250 * u, y + 6 * u, (MENU_W - 272) * u, StringAlignmentFar);
        }
        text(&p, SOFT, T("Haut/Bas : choisir   Gauche/Droite : régler   Fin : fermer", "Up/Down: select   Left/Right: change   End: close"), 13 * u, 18 * u, (MENU_H - 32) * u, (MENU_W - 36) * u, StringAlignmentNear);
    }
    lift(&p);
    return ok;
}

#define HINT_W 620
#define HINT_H 44
static int paint_hint(GpBitmap *image, float u) {
    pencil p; int ok = take(&p, image);
    if (ok) {
        GdipFillRectangle(p.g, dip(&p, 0xEB0E1522), 0, 0, HINT_W * u, HINT_H * u);
        GdipFillRectangle(p.g, dip(&p, colours[opt[COLOUR]].ink), 0, 0, HINT_W * u, 3 * u);
        text(&p, INK, pad.file ? T("Souris ou croix : déplacer     Croix : valider     Rond : annuler", "Mouse or D-pad: move     Cross: confirm     Circle: cancel") : T("Souris ou flèches : déplacer     Entrée : valider     Échap : annuler", "Mouse or arrows: move     Enter: confirm     Esc: cancel"), 15 * u, 0, 12 * u, HINT_W * u, StringAlignmentCenter);
    }
    lift(&p);
    return ok;
}

static BOOL CALLBACK biggest(HWND w, LPARAM found) { // la fenêtre du jeu, pas celles des autres mods
    DWORD pid; RECT r, best = {0}; HWND *out = (HWND *)found;
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || IsIconic(w) || !GetClientRect(w, &r) || r.right < 320 || r.bottom < 240 ||
        (GetWindowLongPtrW(w, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP))) return TRUE;
    if (*out) GetClientRect(*out, &best);
    if ((int64_t)r.right * r.bottom > (int64_t)best.right * best.bottom) *out = w;
    return TRUE;
}
static int in_front(void) {
    DWORD pid = 0; HWND w = GetForegroundWindow();
    return w && !IsIconic(w) && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId();
}

typedef struct { HWND w; HDC dc; HBITMAP dib; HGDIOBJ old; GpBitmap *image; int wide, high, visible; } layer;
static void drop(layer *l) {
    if (l->image) GdipDisposeImage((GpImage *)l->image);
    if (l->old) SelectObject(l->dc, l->old);
    if (l->dib) DeleteObject(l->dib);
    if (l->dc) DeleteDC(l->dc);
    *l = (layer){.w = l->w, .visible = l->visible};
}
static int resize(layer *l, int wide, int high) {
    void *bits = NULL;
    BITMAPINFO bi = {.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = wide, .biHeight = -high, .biPlanes = 1, .biBitCount = 32}};
    if (l->image && l->wide == wide && l->high == high) return 1;
    drop(l);
    if (!(l->dc = CreateCompatibleDC(NULL)) || !(l->dib = CreateDIBSection(l->dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0))) return 0;
    l->old = SelectObject(l->dc, l->dib);
    if (GdipCreateBitmapFromScan0(wide, high, wide * 4, PixelFormat32bppPARGB, bits, &l->image)) return 0;
    l->wide = wide; l->high = high;
    return 1;
}
static int put(layer *l, POINT at) {
    SIZE z = {l->wide, l->high}; POINT zero = {0}; BLENDFUNCTION mix = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    GdiFlush();
    return UpdateLayeredWindow(l->w, NULL, &at, &z, l->dc, &zero, 0, &mix, ULW_ALPHA);
}
static void hide(layer *l) { if (l->visible) ShowWindow(l->w, SW_HIDE); l->visible = 0; }
static void raise_(layer *l, int again) {
    if (!l->visible || again) SetWindowPos(l->w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    l->visible = 1;
}
static double now_ms(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return 1000.0 * (double)t.QuadPart / (double)f.QuadPart; }

// Posé seulement pendant le placement. Le jeu garde sa souris : on lit les mouvements sans rien lui prendre
// (reprendre le Raw Input la lui faisait perdre dans Leonida Atlas). Sa caméra peut donc tourner aussi.
static LRESULT CALLBACK mouse(int code, WPARAM what, LPARAM data) {
    POINT here;
    if (code != HC_ACTION || what != WM_MOUSEMOVE || !GetCursorPos(&here)) return CallNextHookEx(NULL, code, what, data);
    const MSLLHOOKSTRUCT *m = (const MSLLHOOKSTRUCT *)data;
    dx += m->pt.x - here.x; dy += m->pt.y - here.y; moves++;
    return 1; // le curseur ne bouge pas
}
// Une image d'attente, en servant le crochet sans délai : sinon la souris de tout Windows ralentirait. 1 = arrêt demandé.
static int rest(void) {
    DWORD start = GetTickCount(), gone;
    while ((gone = GetTickCount() - start) < 16) {
        MSG m;
        if (MsgWaitForMultipleObjects(1, &stopping, FALSE, 16 - gone, QS_ALLINPUT) == WAIT_OBJECT_0) return 1;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    return WaitForSingleObject(stopping, 0) == WAIT_OBJECT_0;
}
enum { NOT, MOVING, DONE, CANCEL };
static void place(void) { placing = MOVING; dx = dy = moves = 0; home_x = opt[POS_X]; home_y = opt[POS_Y]; }
static int atlas_here(void) { // Fin est à Atlas Menu tant qu'il vit
    HMODULE m = GetModuleHandleW(L"Atlas_Menu.asi");
    atlas_alive_fn alive = m ? (atlas_alive_fn)(void *)GetProcAddress(m, "atlas_menu_alive") : NULL;
    return alive && alive();
}

// Manette, pendant le placement seulement : la croix déplace, Croix ou A valide, Rond ou B annule. Rangée comme keys[].
static unsigned pad_keys(int wanted, DWORD now) {
    static DWORD began; static int free;
    if (!wanted) { if (began) { pad_close(); began = 0; } return 0; }
    if (!began) { began = now ? now : 1; free = 0; }
    unsigned b = PAD_STATE(now);
    if (!b && now - began > 300) free = 1; // le bouton qui a lancé le placement ne doit pas le valider
    return !free ? 0 : (b & PAD_UP ? 2 : 0) | (b & PAD_DOWN ? 4 : 0) | (b & PAD_LEFT ? 8 : 0) | (b & PAD_RIGHT ? 16 : 0) | (b & PAD_OK ? 32 : 0) | (b & PAD_BACK ? 128 : 0);
}
// Lit le clavier avec GetAsyncKeyState : register_key de VISE se tait avec la génération d'images.
static int keyboard(int front, DWORD now) { // 1 = redessiner, 2 = réglage changé
    static const int keys[] = {VK_END, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_BACK, VK_ESCAPE};
    static int held[8], drain; static DWORD next[8];
    int result = 0, any = 0;
    for (int i = 0; i < ROWS; i++) { // demandes d'Atlas Menu
        LONG n = InterlockedExchange(&asked[i], 0);
        if (n && i == RESET) { defaults(); result |= 3; }
        else if (n && i == PLACE && !placing) { place(); guided = menu_open = 1; result |= 1; for (int k = 0; k < 8; k++) held[k] = 2; }
        else for (; n; n += n > 0 ? -1 : 1) if (change(i, n > 0 ? 1 : -1, 0)) result |= 3;
    }
    unsigned buttons = pad_keys(placing || drain, now);
    for (int i = 0; i < 8; i++) {
        int down = front && ((GetAsyncKeyState(keys[i]) & 0x8000) || buttons >> i & 1), repeat = 0;
        any |= down;
        if (!down) { held[i] = 0; continue; }
        if (held[i]) { // seules les flèches se répètent, si elles ont été enfoncées menu ouvert
            if (held[i] == 2 || i < 1 || i > 4 || (int)(now - next[i]) < 0) continue;
            repeat = 1;
        }
        next[i] = now + (repeat ? 25 : 400);
        held[i] = menu_open ? 1 : 2;
        if (!menu_open) {
            if (i || atlas_here()) continue;
            menu_open = 1; result |= 1;
            for (int k = 0; k < 8; k++) held[k] = 2;
            break;
        }
        if (placing) {
            int step = repeat ? 16 : 1;
            if (i == 1 || i == 2) dy += i == 1 ? -step : step;
            else if (i == 3 || i == 4) dx += i == 3 ? -step : step;
            else { placing = i == 0 || i == 5 ? DONE : CANCEL; drain = guided; }
            continue;
        }
        if (i == 0 || i > 5) { menu_open = 0; drain = 1; break; }
        result |= 1;
        if (i < 3) selected = (selected + (i == 1 ? ROWS - 1 : 1)) % ROWS;
        else if (i == 5 && selected == RESET) { defaults(); result |= 2; }
        else if (i == 5 && selected == PLACE) place();
        else if (selected < PLACE && (i < 5 || rows[selected].max < 10) && change(selected, i == 3 ? -1 : 1, repeat)) result |= 2;
    }
    if (!any) drain = 0;
    if ((menu_open && front) || drain) menu_at = (LONG)now; // jusqu'au relâchement de la touche qui ferme
    return result;
}

static void show_loop(HWND dial_window, HWND menu_window) {
    layer dial = {.w = dial_window}, menu = {.w = menu_window}; HWND game = NULL; HHOOK hook = NULL;
    float drawn_mm = -1, drawn_r = -1; double last = now_ms(); // valeurs animées
    int number0 = -1, r0 = -2, step0 = -1, told = 0, timed = 0, unsaved = 0, high0 = 0, hinted = 0; DWORD searched = 0, changed = 0; POINT p0 = {0}, m0 = {0};
    while (!rest()) {
        RECT area; POINT base = {0}; DWORD now = GetTickCount();
        int again = !game || !IsWindow(game) || now - searched > 1000;
        if (again) { game = NULL; EnumWindows(biggest, (LPARAM)&game); searched = now; }
        int front = in_front(), did = keyboard(front, now);
        if (placing && !front) placing = CANCEL; // Alt+Tab : rendre la souris tout de suite
        if (placing == MOVING && !hook && !(hook = SetWindowsHookExW(WH_MOUSE_LL, mouse, GetModuleHandleW(NULL), 0)) && !noted) {
            snprintf(note, sizeof note, "[VI_Speedometer] mouse unavailable, Windows error %lu: use the arrow keys", GetLastError()); noted = 1;
        }
        if (placing >= DONE) {
            if (hook) UnhookWindowsHookEx(hook);
            hook = NULL;
            if (placing == CANCEL) { opt[POS_X] = home_x; opt[POS_Y] = home_y; }
            if (!noted) { snprintf(note, sizeof note, "[VI_Speedometer] placement %s, %ld mouse moves", placing == DONE ? "confirmed" : "cancelled", moves); noted = 1; }
            placing = NOT; did |= 3;
            if (guided) guided = menu_open = 0;
        }
        if (did & 2) { unsaved = 1; changed = now; }
        // Le jeu se ferme sans prévenir : ne pas attendre l'arrêt pour enregistrer.
        if (unsaved && ((!menu_open && !recent(watched, 300)) || now - changed > 1000)) {
            unsaved = 0;
            if (!store() && !noted) { snprintf(note, sizeof note, "[VI_Speedometer] settings not saved, Windows error %lu", GetLastError()); noted = 1; }
        }
        int live = driving && recent(ticked, 1000);
        if (!front || !game || !GetClientRect(game, &area) || !ClientToScreen(game, &base)) { hide(&dial); hide(&menu); continue; }
        float lines = fminf((float)area.bottom, area.right * 9 / 16.0f);
        float scale = lines / 1080 * opt[SIZE_] / 100;
        int side = (int)lroundf(themes[opt[THEME]].wide * scale), tall = (int)lroundf(themes[opt[THEME]].high * scale), gap = (int)(lines * 0.012f), failed = 0;
        int room_x = area.right - side - 2 * gap, room_y = area.bottom - tall - 2 * gap; // place libre, toujours sous 10000 pixels
        if (room_x < 1 || room_y < 1) { hide(&dial); hide(&menu); continue; }
        int x = (room_x * opt[POS_X] + 5000) / 10000, y = (room_y * opt[POS_Y] + 5000) / 10000;
        if (placing && (dx || dy)) {
            x = max(0, min(room_x, x + dx)); y = max(0, min(room_y, y + dy)); dx = dy = 0;
            opt[POS_X] = (x * 10000 + room_x / 2) / room_x; opt[POS_Y] = (y * 10000 + room_y / 2) / room_y;
        }
        double clock = now_ms(); float gone = dial.visible ? (float)(clock - last) : 1e6f; last = clock; // à l'apparition, pas d'animation
        if ((opt[SHOWN] || placing) && ((live && !paused && !recent(mapped, 600)) || menu_open || recent(watched, 300)) && tall >= 16) {
            drawn_mm = ease(drawn_mm, live ? (float)pace : 35556, gone, 60);
            drawn_r = ease(drawn_r, !opt[ENGINE] ? -1 : live ? (float)rpm : 5400, gone, 20);
            LONG mm = lroundf(drawn_mm); int r = drawn_r < 0 ? -1 : (int)lroundf(drawn_r / 10) * 10, number = speed_shown(mm), step = mm / 150;
            POINT at = {base.x + gap + x, base.y + gap + y};
            if (!dial.visible || (did & 2) || side != dial.wide || tall != dial.high || number != number0 || step != step0 || r != r0 || at.x != p0.x || at.y != p0.y) {
                double t0 = now_ms();
                failed = !resize(&dial, side, tall) || !paint(dial.image, scale, mm, r) || !put(&dial, at);
                double took = now_ms() - t0;
                total += took; frames++; slowest = fmax(slowest, took);
                number0 = number; step0 = step; r0 = r; p0 = at;
            }
            if (!failed) raise_(&dial, again);
        } else hide(&dial);
        if (menu_open && !failed) {
            float u = lines / 1080; int wide = (int)((placing ? HINT_W : MENU_W) * u), high = (int)((placing ? HINT_H : MENU_H) * u), edge = (int)(58 * u);
            POINT at = {base.x + (opt[POS_X] < 5000 ? area.right - wide - edge : edge), base.y + (area.bottom - high) / 2}; // à l'opposé du compteur
            if (placing) { at.x = base.x + (area.right - wide) / 2; at.y = base.y + (opt[POS_Y] < 5000 ? area.bottom - high - edge : edge); }
            if (!menu.visible || did || placing != hinted || high != high0 || at.x != m0.x || at.y != m0.y) {
                failed = !resize(&menu, wide, high) || !(placing ? paint_hint : paint_menu)(menu.image, u) || !put(&menu, at);
                high0 = high; m0 = at; hinted = placing;
            }
            if (!failed) raise_(&menu, again);
        } else hide(&menu);
        if (failed) {
            if (!told && !noted) { snprintf(note, sizeof note, "[VI_Speedometer] cannot draw, Windows error %lu", GetLastError()); noted = told = 1; }
            hide(&dial); hide(&menu); drop(&dial); drop(&menu);
            if (hook) { UnhookWindowsHookEx(hook); hook = NULL; } // jamais d'attente avec le crochet posé
            if (placing) placing = CANCEL;
            if (WaitForSingleObject(stopping, 1000) != WAIT_TIMEOUT) break; // nouvel essai une seconde plus tard
            continue;
        }
        if (!told && !noted && dial.visible) { snprintf(note, sizeof note, "[VI_Speedometer] visible: game %ldx%ld, speedometer %d px", area.right, area.bottom, side); noted = told = 1; }
        if (!timed && !noted && frames >= 1000) { snprintf(note, sizeof note, "[VI_Speedometer] 1000 draws: average %.2f ms, worst %.2f ms", total / frames, slowest); noted = timed = 1; }
    }
    if (hook) UnhookWindowsHookEx(hook);
    if (unsaved) store();
    pad_close(); drop(&dial); drop(&menu);
}
static HWND sheet(HINSTANCE module, const wchar_t *title) { // transparente aux clics, ne prend jamais le clavier
    return CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        L"VI_Speedometer", title, WS_POPUP, 0, 0, 1, 1, NULL, NULL, module, NULL);
}
static DWORD WINAPI show(void *module) {
    ULONG_PTR token; GdiplusStartupInput in = {1, NULL, FALSE, FALSE};
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = module, .lpszClassName = L"VI_Speedometer"};
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // ce fil seulement, pas le jeu
    if (GdiplusStartup(&token, &in, NULL)) { snprintf(note, sizeof note, "[VI_Speedometer] GDI+ unavailable"); noted = 1; return 1; }
    RegisterClassW(&wc);
    HWND dial = sheet(module, L"VI Speedometer"), menu = sheet(module, L"VI Speedometer menu");
    if (dial && menu) show_loop(dial, menu);
    else { snprintf(note, sizeof note, "[VI_Speedometer] cannot create the window, Windows error %lu", GetLastError()); noted = 1; }
    if (dial) DestroyWindow(dial);
    if (menu) DestroyWindow(menu);
    UnregisterClassW(wc.lpszClassName, module);
    GdiplusShutdown(token);
    return 0;
}

static int link_row(int i, int language, wchar_t label[48], wchar_t out[32]) {
    label[0] = out[0] = 0; watched = (LONG)GetTickCount(); // l'aperçu suit
    if (i < 0 || i >= ROWS) return 0;
    wcscpy(label, label_of(i, !!language));
    if (i < PLACE) value(i, !!language, out);
    return i >= PLACE;
}
static int link_turn(int i, int way, int repeat) { // déposé pour le fil d'affichage, seul à écrire les réglages
    if (i < 0 || i >= ROWS || (i >= PLACE && way)) return 0;
    if (i < PLACE && ((!way && rows[i].max >= 10) || (repeat && rows[i].max < 10))) return 0; // comme dans notre menu
    InterlockedExchangeAdd(&asked[i], way < 0 ? -1 : 1);
    return i == PLACE;
}
static int link_busy(void) { return placing || recent(menu_at, 250); }
__declspec(dllexport) const atlas_link *atlas_link_v1(void) {
    static const atlas_link link = {sizeof link, {L"Compteur", L"Speedometer"}, ROWS, link_row, link_turn, link_busy};
    return worker ? &link : NULL;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1 *h) {
    char m[120];
    if (listening.id) h->unsubscribe_event(h->ctx, listening);
    if (ticking.id) h->unregister_tick(h->ctx, ticking);
    if (worker) { SetEvent(stopping); WaitForSingleObject(worker, INFINITE); CloseHandle(worker); }
    if (stopping) CloseHandle(stopping);
    worker = stopping = NULL; ticking = listening = (vise_handle_t){0};
    snprintf(m, sizeof m, "[VI_Speedometer] stopped: %u draws, average %.2f ms, worst %.2f ms", frames, frames ? total / frames : 0, slowest);
    if (h->log) say(m);
}
VISE_PLUGIN_ENTRY(const vise_host_api_v1 *h, vise_plugin_info_v1 *info) {
    // VISE donne une fiche vide (taille 0) : ne pas la contrôler. Seulement l'ABI 1.1 : ne pas utiliser vise_host_compatible(), qui exigerait la version du SDK.
    if (!h || !info) return VISE_ERR_INVALID_ARG;
    if (h->abi_major != 1 || h->abi_minor < 1 || h->size < offsetof(vise_host_api_v1, is_menu_open)) return VISE_ERR_ABI_MISMATCH;
    HMODULE self = NULL;
    host = h; driving = noted = paused = 0; mapped = (LONG)(GetTickCount() - 1000); lost = 0; menu_open = selected = placing = guided = 0; menu_at = watched = (LONG)(GetTickCount() - 1000); rpm = -1; frames = 0; total = slowest = 0;
    *info = (vise_plugin_info_v1){sizeof *info, 1, 1, {"VI Speedometer", 14}, {VERSION, sizeof VERSION - 1}, {"Litchy", 6}};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void *)tick, &self);
    load(self);
    if (h->register_tick(h->ctx, tick, NULL, &ticking) != VISE_OK) return VISE_ERR_UNAVAILABLE;
    if (!(stopping = CreateEventW(NULL, TRUE, FALSE, NULL)) || !(worker = CreateThread(NULL, 0, show, self, 0, NULL))) {
        vise_plugin_shutdown(h);
        return VISE_ERR_INTERNAL;
    }
    static const vise_str_view_t open = {"leonida_atlas.open", 18}; // messages : ABI 1.3, facultatifs
    if (h->abi_minor >= 3 && h->size >= offsetof(vise_host_api_v1, register_script) && h->subscribe_event && h->unsubscribe_event &&
        h->subscribe_event(h->ctx, open, map_open, NULL, &listening) != VISE_OK) listening = (vise_handle_t){0};
    say("[VI_Speedometer] " VERSION " loaded, End = menu");
    return VISE_OK;
}
