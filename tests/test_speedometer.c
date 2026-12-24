// Fait tourner le compteur avec un faux VISE et une fausse fenêtre de jeu, placée hors de l'écran.
#include <windows.h>
#include <stdio.h>
static HWND front; static volatile SHORT keys_down[256];
// Fausse souris : le vrai crochet Windows bloquerait la souris de la personne pendant les tests.
static HOOKPROC hooked; static volatile LONG push_x, push_y, refuse_hook; static LRESULT eaten, passed;
static HHOOK WINAPI fake_hook(int kind, HOOKPROC f, HINSTANCE m, DWORD thread) { (void)m; if (refuse_hook || kind != WH_MOUSE_LL || thread) return NULL; hooked = f; return (HHOOK)1; }
static BOOL WINAPI fake_unhook(HHOOK h) { (void)h; hooked = NULL; return TRUE; }
static BOOL fake_cursor(POINT *p) { p->x = 500; p->y = 400; return TRUE; }
static HWND fake_front(void) { // appelée par le fil d'affichage à chaque image, comme le vrai crochet
    MSLLHOOKSTRUCT m = {.pt = {500 + push_x, 400 + push_y}};
    if (hooked && (push_x || push_y)) { push_x = push_y = 0; eaten = hooked(HC_ACTION, WM_MOUSEMOVE, (LPARAM)&m); passed = hooked(HC_ACTION, WM_LBUTTONDOWN, (LPARAM)&m); }
    return front;
}
static LANGID windows_language = MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH_CANADIAN); static LANGID fake_language(void) { return windows_language; }
static volatile LONG refuse_draw; static BOOL WINAPI fake_update(HWND w, HDC a, POINT *b, SIZE *c, HDC d, POINT *e, COLORREF f, BLENDFUNCTION *g, DWORD h) { return !refuse_draw && UpdateLayeredWindow(w, a, b, c, d, e, f, g, h); }
static SHORT fake_key(int k) { return keys_down[k & 255]; }
#define GetForegroundWindow fake_front
#define GetAsyncKeyState fake_key
#define SetWindowsHookExW fake_hook
#define UnhookWindowsHookEx fake_unhook
#define GetCursorPos fake_cursor
#define GetUserDefaultUILanguage fake_language
#define UpdateLayeredWindow fake_update
static volatile LONG atlas_present; static int fake_alive(void) { return atlas_present == 1; } // 2 : chargé, mais en panne
static HMODULE WINAPI fake_module(LPCWSTR n) { return n && !wcscmp(n, L"Atlas_Menu.asi") ? (HMODULE)(intptr_t)(atlas_present ? 1 : 0) : GetModuleHandleW(n); }
static FARPROC WINAPI fake_proc(HMODULE m, LPCSTR n) { return m != (HMODULE)(intptr_t)1 ? GetProcAddress(m, n) : strcmp(n, "atlas_menu_alive") ? NULL : (FARPROC)(void *)fake_alive; }
#define GetModuleHandleW fake_module
#define GetProcAddress fake_proc
static volatile LONG fake_pad, pad_reads;
#define PAD_STATE(now) (InterlockedIncrement(&pad_reads), (unsigned)fake_pad)
#include "../src/speedometer.c"
#define CHECK(c) do { if (!(c)) { printf("ECHEC ligne %d: %s\n", __LINE__, #c); return 1; } } while (0)

static int game_paused, subscribed; static volatile LONG frozen; static float speed = 27.7778f, engine = 5400; static int seated, no_speed, no_rpm; static vise_tick_fn ticker; static char said[4096];
static void VISE_CALL f_log(void *c, vise_log_level_t l, vise_str_view_t m) { (void)c; (void)l; strncat(said, m.data, m.len); strcat(said, "\n"); }
static vise_status_t VISE_CALL f_tick(void *c, vise_tick_fn f, void *u, vise_handle_t *h) { (void)c; (void)u; ticker = f; h->id = 1; return VISE_OK; }
static vise_status_t VISE_CALL f_untick(void *c, vise_handle_t h) { (void)c; (void)h; ticker = NULL; return VISE_OK; }
static vise_status_t VISE_CALL f_native(void *c, uint64_t hash, vise_native_ctx_v1 *n) {
    (void)c; n->return_count = 1;
    if (hash == PLAYER_PED_ID) { n->returns[0] = 7; n->returns[1] = 8; n->return_count = 2; }
    else if (hash == VEHICLE_USED) { // le personnage occupe deux cases
        if (n->arg_count != 3 || n->args[0] != 7 || n->args[1] != 8) return VISE_ERR_INVALID_ARG;
        n->returns[0] = 0; n->returns[1] = seated ? 9 : 0; n->return_count = 2;
    }
    else if (hash == PAUSE_STATE) { if (game_paused < 0) return VISE_ERR_NOT_FOUND; n->returns[0] = 0xAB00 | game_paused; } // seul l'octet bas compte
    else if (hash == DISABLE_CONTROL) { // groupe 0, nom de la commande, oui
        if (n->arg_count != 3 || n->args[0] || n->args[2] != 1) return VISE_ERR_INVALID_ARG;
        frozen |= n->args[1] == 0xA987235F ? 1 : n->args[1] == 0xD2047988 ? 2 : 4; n->return_count = 0;
    }
    else if (n->arg_count != 2 || n->args[1] != 9) return VISE_ERR_INVALID_ARG;
    else if (hash == ENTITY_EXISTS) n->returns[0] = 1;
    else if (hash == ENTITY_SPEED) { if (no_speed) return VISE_ERR_NOT_FOUND; memcpy(n->returns, &speed, 4); }
    else if (hash == ENGINE_RPM) { if (no_rpm) return VISE_ERR_NOT_FOUND; memcpy(n->returns, &engine, 4); }
    else return VISE_ERR_NOT_FOUND;
    return VISE_OK;
}
static vise_status_t VISE_CALL f_sub(void *c, vise_str_view_t n, vise_event_fn f, void *u, vise_handle_t *h) { (void)c; (void)u; (void)f; subscribed += n.len == 18 && !memcmp(n.data, "leonida_atlas.open", 18); h->id = 5; return VISE_OK; }
static vise_status_t VISE_CALL f_unsub(void *c, vise_handle_t h) { (void)c; subscribed -= h.id == 5; return VISE_OK; }
static HWND own(const wchar_t *title) { // les deux moitiés tournent en même temps : seulement nos fenêtres
    // Windows peut rater une fenêtre pendant qu'elle repasse au premier plan : réessayer avant de la dire absente.
    for (int i = 0; i < 10; i++, Sleep(3)) {
        HWND w = NULL; DWORD who;
        while ((w = FindWindowExW(NULL, w, L"VI_Speedometer", title))) {
            GetWindowThreadProcessId(w, &who);
            if (who == GetCurrentProcessId()) { if (i) printf("fenetre retrouvee a l'essai %d\n", i + 1); return w; }
        }
    }
    return NULL;
}
static HWND overlay(void) { return own(L"VI Speedometer"); }
static HWND panel(void) { return own(L"VI Speedometer menu"); }
static volatile LONG blocked; static void fake_block(uint32_t what) { if (what & 1) blocked = (LONG)what; }
static int shown(int want) { // laisse au fil d'affichage le temps de réagir, le jeu continuant de tourner
    for (int i = 0; i < 100; i++) {
        MSG m; while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (ticker) ticker(NULL, 0.016);
        Sleep(20);
        if (i > 5 && !!IsWindowVisible(overlay()) == want) return 1;
    }
    return 0;
}
static void hold(int k, int ms) { keys_down[k] = (SHORT)0x8000; Sleep(ms); keys_down[k] = 0; Sleep(60); }
static void press(int k) { hold(k, 60); }
static int until(int k, int row, int want) { // touche maintenue jusqu'à la limite, 5 s au plus
    keys_down[k] = (SHORT)0x8000; for (int i = 0; i < 250 && opt[row] != want; i++) Sleep(20);
    Sleep(80); keys_down[k] = 0; Sleep(60);
    return opt[row] == want;
}
static void go(int row) { while (selected != row) press(VK_DOWN); }
static int save(const wchar_t *file, int size, int v, int r) { // image de contrôle, à regarder
    static const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    ULONG_PTR t; GdiplusStartupInput in = {1, NULL, FALSE, FALSE}; GpBitmap *b = NULL; ARGB mid = 0, corner = 1;
    if (GdiplusStartup(&t, &in, NULL) || GdipCreateBitmapFromScan0(size, size, 0, PixelFormat32bppPARGB, NULL, &b)) return 0;
    int ok = paint(b, size / 194.0f, (LONG)(v / 0.0036f + 0.5f), r);
    GdipBitmapGetPixel(b, size / 2, size / 5, &mid); GdipBitmapGetPixel(b, 0, 0, &corner);
    ok = ok && mid >> 24 >= (ARGB)opt[BACK] * 2 && corner >> 24 == 0 && !GdipSaveImageToFile((GpImage *)b, file, &png, NULL);
    GdipDisposeImage((GpImage *)b); GdiplusShutdown(t);
    return ok;
}
static int board(const wchar_t *file) { // planche : chaque thème, quatre cas, sur fond sombre puis clair
    static const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    static const int cases[4][6] = {{100, 5400, 0, 0, 80, 1}, {288, 8200, 0, 2, 80, 1}, {100, 5400, 1, 1, 0, 1}, {1999, -1, 0, 3, 40, 1}}; // vitesse, régime, unité, couleur, fond
    ULONG_PTR t; GdiplusStartupInput in = {1, NULL, FALSE, FALSE}; GpBitmap *all = NULL; GpGraphics *g = NULL; GpSolidFill *f = NULL; int ok = 1;
    if (GdiplusStartup(&t, &in, NULL) || GdipCreateBitmapFromScan0(1120, 1000, 0, PixelFormat32bppPARGB, NULL, &all) || GdipGetImageGraphicsContext((GpImage *)all, &g) || GdipCreateSolidFill(0xFF2A3038, &f)) return 0;
    GdipFillRectangle(g, (GpBrush *)f, 0, 0, 560, 1000); GdipSetSolidFillColor(f, 0xFFC9D2D8); GdipFillRectangle(g, (GpBrush *)f, 560, 0, 560, 1000);
    for (int i = 0; i < THEMES; i++) for (int k = 0; k < 4; k++) {
        const int *c = cases[k]; GpBitmap *b = NULL; ARGB mid = 0;
        opt[THEME] = i; opt[UNIT] = c[2]; opt[COLOUR] = c[3]; opt[BACK] = c[4];
        ok = ok && !GdipCreateBitmapFromScan0(themes[i].wide, themes[i].high, 0, PixelFormat32bppPARGB, NULL, &b) && paint(b, 1, (LONG)(c[0] / 0.0036f), c[1]);
        if (!ok) break;
        GdipBitmapGetPixel(b, themes[i].wide / 2, themes[i].high / 4, &mid); ok = mid >> 24 >= (ARGB)opt[BACK] * 2; // fond présent
        GdipDrawImageRectI(g, (GpImage *)b, k * 280 + 14, i * 200 + 3, themes[i].wide, themes[i].high); GdipDisposeImage((GpImage *)b);
    }
    ok = ok && !GdipSaveImageToFile((GpImage *)all, file, &png, NULL);
    GdipDeleteBrush((GpBrush *)f); GdipDeleteGraphics(g); GdipDisposeImage((GpImage *)all); GdiplusShutdown(t);
    return ok;
}
static int save_menu(const wchar_t *file, int wide, int high, int (*draw)(GpBitmap *, float)) {
    static const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    ULONG_PTR t; GdiplusStartupInput in = {1, NULL, FALSE, FALSE}; GpBitmap *b = NULL;
    if (GdiplusStartup(&t, &in, NULL) || GdipCreateBitmapFromScan0(wide, high, 0, PixelFormat32bppPARGB, NULL, &b)) return 0;
    selected = SIZE_; int ok = draw(b, 1) && !GdipSaveImageToFile((GpImage *)b, file, &png, NULL); selected = 0;
    GdipDisposeImage((GpImage *)b); GdiplusShutdown(t);
    return ok;
}
static int test_lien(vise_host_api_v1 *h, vise_plugin_info_v1 *info) { // ce qu'Atlas Menu voit et demande
    wchar_t label[48], v[32]; const atlas_link *k = atlas_link_v1();
    CHECK(k && k->size == sizeof *k && k->rows == ROWS && !wcscmp(k->name[0], L"Compteur") && !wcscmp(k->name[1], L"Speedometer"));
    // Fin : à Atlas Menu s'il vit, sinon à nous.
    atlas_present = 1; press(VK_END); CHECK(!menu_open); atlas_present = 2; press(VK_END); CHECK(menu_open); press(VK_END);
    atlas_present = 0; press(VK_END); CHECK(menu_open); press(VK_END); CHECK(!menu_open); atlas_present = 1;
    CHECK(!k->row(SIZE_, 0, label, v) && !wcscmp(label, L"Taille") && !wcscmp(v, L"100 %"));
    CHECK(!k->row(SIZE_, 1, label, v) && !wcscmp(label, L"Size")); k->row(ENGINE, 1, label, v); CHECK(!wcscmp(v, L"Yes")); // langue d'Atlas Menu, pas la nôtre
    k->row(LANGUAGE, 1, label, v); CHECK(!wcscmp(label, L"Language") && !wcscmp(v, L"Français"));
    CHECK(k->row(PLACE, 0, label, v) == 1 && !wcscmp(label, L"Déplacer le compteur") && !v[0] && k->row(RESET, 1, label, v) == 1 && !wcscmp(label, L"Default settings"));
    #define TURN(row, way, again) (k->turn(row, way, again), Sleep(80))
    TURN(SIZE_, 1, 0); CHECK(opt[SIZE_] == 105); opt[SIZE_] = 200; TURN(SIZE_, 1, 0); CHECK(opt[SIZE_] == 200); opt[SIZE_] = 100;
    TURN(THEME, -1, 0); CHECK(opt[THEME] == THEMES - 1); TURN(THEME, 1, 1); CHECK(opt[THEME] == THEMES - 1); TURN(THEME, 0, 0); CHECK(opt[THEME] == 0); // Entrée avance
    TURN(SIZE_, 0, 0); CHECK(opt[SIZE_] == 100); TURN(-1, 1, 0); TURN(ROWS, 1, 0); // hors du menu : rien
    for (int i = 0; i < 5; i++) k->turn(SIZE_, 1, 1);
    Sleep(80); CHECK(opt[SIZE_] == 125); // aucun appui perdu
    TURN(RESET, 1, 0); CHECK(opt[SIZE_] == 125); TURN(RESET, 0, 0); CHECK(opt[SIZE_] == 100);
    // À pied, l'aperçu suit la page d'Atlas Menu.
    seated = 0; CHECK(shown(0)); for (int i = 0; i < 12; i++) { k->row(0, 0, label, v); Sleep(30); if (ticker) ticker(NULL, .016); }
    CHECK(IsWindowVisible(overlay()) && !IsWindowVisible(panel())); Sleep(450); CHECK(!IsWindowVisible(overlay())); seated = 1; CHECK(shown(1));
    // Placement : Entrée est encore enfoncée quand Atlas Menu se ferme.
    CHECK(!k->busy() && !k->turn(PLACE, 1, 0) && !placing); keys_down[VK_RETURN] = (SHORT)0x8000; CHECK(k->turn(PLACE, 0, 0) == 1); Sleep(500);
    CHECK(placing && hooked && k->busy() && IsWindowVisible(panel())); keys_down[VK_RETURN] = 0; Sleep(60); int from = opt[POS_X];
    push_x = -300; Sleep(100); CHECK(opt[POS_X] < from); keys_down[VK_END] = (SHORT)0x8000; Sleep(500); // Fin valide, sans rouvrir de menu
    CHECK(!placing && !hooked && !menu_open && k->busy() && !IsWindowVisible(panel())); keys_down[VK_END] = 0; Sleep(400); CHECK(!k->busy());
    int kept = opt[POS_X]; CHECK(kept < from); k->turn(PLACE, 0, 0); Sleep(80); push_x = 90; Sleep(80); press(VK_ESCAPE); CHECK(!placing && !menu_open && opt[POS_X] == kept);
    k->turn(PLACE, 0, 0); Sleep(80); HWND seen = front; front = GetDesktopWindow(); Sleep(100); CHECK(!placing && !hooked && !menu_open);
    // À la manette : Croix est encore enfoncée quand le placement commence.
    front = seen; Sleep(400); pad_reads = 0; Sleep(100); CHECK(!pad_reads); // jamais lue hors du placement
    fake_pad = PAD_OK; k->turn(PLACE, 0, 0); Sleep(600); CHECK(placing); fake_pad = 0; Sleep(60); from = opt[POS_X];
    fake_pad = PAD_LEFT; Sleep(700); fake_pad = 0; Sleep(60); CHECK(placing && opt[POS_X] < from); // la croix déplace
    fake_pad = PAD_OK; Sleep(500); CHECK(!placing && !hooked && !menu_open && k->busy()); // validé ; occupé jusqu'au relâchement
    fake_pad = 0; Sleep(400); CHECK(!k->busy()); kept = opt[POS_X]; pad_reads = 0; Sleep(100); CHECK(!pad_reads);
    k->turn(PLACE, 0, 0); Sleep(400); fake_pad = PAD_RIGHT; Sleep(200); fake_pad = PAD_BACK; Sleep(100); fake_pad = 0; Sleep(100); CHECK(!placing && opt[POS_X] == kept); // Rond annule
    TURN(COLOUR, 1, 0); int colour = opt[COLOUR]; vise_plugin_shutdown(h); CHECK(!atlas_link_v1()); // inactif : plus de page
    h->size = sizeof *h; h->abi_minor = 10; h->subscribe_event = f_sub; h->unsubscribe_event = f_unsub;
    CHECK(vise_plugin_init(h, info) == VISE_OK && subscribed == 1); vise_plugin_shutdown(h); CHECK(!subscribed);
    memset(opt, 0, sizeof opt); CHECK(vise_plugin_init(h, info) == VISE_OK && opt[COLOUR] == colour && opt[POS_X] == kept && atlas_link_v1()); atlas_present = 0;
    return 0;
}
// Sans argument : tout. « affichage », « menu » ou « lien » : une partie, à lancer depuis des copies pour avoir des fichiers de réglages séparés.
int main(int count, char **args) {
    int half = count < 2 ? 0 : !strcmp(args[1], "menu") ? 2 : strcmp(args[1], "lien") ? 1 : 3; wchar_t settings[MAX_PATH];
    GetModuleFileNameW(NULL, settings, MAX_PATH); wcscpy(settings + wcslen(settings) - 4, L".ini");
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    vise_host_api_v1 h = {.size = sizeof h, .abi_major = 1, .abi_minor = 10, .log = f_log, .register_tick = f_tick, .unregister_tick = f_untick, .invoke_native = f_native};
    vise_plugin_info_v1 info = {0}; // comme le vrai VISE : fiche vide, au plugin de la remplir
    DeleteFileW(settings); defaults();
    if (half < 2) {
    CHECK(save(L"build/compteur-360.png", 360, 100, 5400));
    CHECK(save(L"build/compteur-170-sans-regime.png", 170, 288, -1));
    CHECK(save(L"build/compteur-520-zone-rouge.png", 520, 212, 8200));

    opt[UNIT] = 1; opt[COLOUR] = 1; opt[BACK] = 30; CHECK(save(L"build/compteur-270-mph-rose.png", 270, 100, 5400)); defaults();
    CHECK(save_menu(L"build/menu.png", MENU_W, MENU_H, paint_menu) && save_menu(L"build/aide-placement.png", HINT_W, HINT_H, paint_hint));
    opt[LANGUAGE] = 1; CHECK(save_menu(L"build/menu-en.png", MENU_W, MENU_H, paint_menu) && save_menu(L"build/aide-placement-en.png", HINT_W, HINT_H, paint_hint) && board(L"build/themes.png")); defaults();
    }
    CHECK(opt[LANGUAGE] == 0); windows_language = MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN); defaults(); CHECK(opt[LANGUAGE] == 1); // Windows en français, sinon anglais
    windows_language = MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH_CANADIAN); defaults();
    CHECK(recent((LONG)GetTickCount() + 40, 250) && recent((LONG)GetTickCount() - 100, 250) && !recent((LONG)GetTickCount() - 400, 250)); // écrit par l'autre fil juste après notre lecture de l'heure
    float e = 0; for (int i = 0; i < 60; i++) { float n = ease(e, 5000, 16, 20); CHECK(n >= e && n <= 5000); e = n; } // sans dépasser, et arrive pile
    CHECK(e == 5000 && ease(5000, 0, 5000, 20) == 0 && ease(-1, 5000, 16, 20) == 5000 && ease(5000, -1, 16, 20) == -1);
    CHECK(vise_plugin_init(NULL, &info) != VISE_OK);
    h.abi_major = 2; CHECK(vise_plugin_init(&h, &info) == VISE_ERR_ABI_MISMATCH); h.abi_major = 1;
    h.size = offsetof(vise_host_api_v1, invoke_native); CHECK(vise_plugin_init(&h, &info) == VISE_ERR_ABI_MISMATCH);
    h.size = offsetof(vise_host_api_v1, is_menu_open); h.abi_minor = 1; // le plus ancien VISE accepté
    CHECK(vise_plugin_init(&h, &info) == VISE_OK && info.abi_major == 1 && info.abi_minor == 1 && ticker);

    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"FauxJeu"}; RegisterClassW(&wc);
    HWND owner = CreateWindowExW(0, L"FauxJeu", L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, wc.hInstance, NULL); // jamais montrée : garde le faux jeu hors de la barre des tâches
    HWND game = CreateWindowExW(0, L"FauxJeu", L"Faux jeu", WS_POPUP, -9000, -9000, 1920, 1080, owner, NULL, wc.hInstance, NULL);
    CHECK(game); ShowWindow(game, SW_SHOWNOACTIVATE); front = game;

    CHECK(shown(0));                                   // à pied : rien
    press(VK_DOWN); CHECK(!selected && !blocked);      // menu fermé : les flèches restent au jeu
    block = fake_block;
    press(VK_END); CHECK(shown(1) && IsWindowVisible(panel()) && blocked); // Fin : menu et aperçu, clavier retiré au jeu
    press(VK_END); CHECK(shown(0) && !IsWindowVisible(panel()));
    Sleep(300); blocked = 0; ticker(NULL, 0.016); CHECK(!blocked); // clavier rendu au jeu
    seated = 1; CHECK(shown(1)); CHECK(driving && speed_shown(pace) == 100 && rpm == 5400);
    game_paused = 1; CHECK(shown(0)); press(VK_END); CHECK(shown(1)); press(VK_END); CHECK(shown(0)); // menu pause du jeu : caché, sauf pour le régler
    game_paused = -1; CHECK(shown(1)); game_paused = 0; CHECK(shown(1)); // jeu qui ne répond pas : affiché comme avant
    map_open(NULL, (vise_str_view_t){0}, (vise_str_view_t){0}); CHECK(shown(0)); CHECK(shown(1)); // carte ouverte : caché, puis revient quand elle se tait

    RECT a, b; GetWindowRect(overlay(), &a);
    if (half < 2) {
    CHECK(a.left > -9000 && a.right <= -9000 + 1920 && a.top > -9000 && a.bottom <= -9000 + 1080 && a.right - a.left == a.bottom - a.top);
    LONG_PTR ex = GetWindowLongPtrW(overlay(), GWL_EXSTYLE); // ne prend ni la souris ni le clavier
    CHECK((ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) == (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE));
    static const int sizes[][2] = {{1280, 720}, {2560, 1440}, {3440, 1440}, {3840, 2160}};
    for (int i = 0; i < 4; i++) { // la fenêtre suit la taille et la position du jeu
        SetWindowPos(game, NULL, -9500, -9100, sizes[i][0], sizes[i][1], SWP_NOZORDER | SWP_NOACTIVATE); CHECK(shown(1)); Sleep(60); GetWindowRect(overlay(), &b);
        RECT g; GetClientRect(game, &g);
        CHECK(b.left > -9500 && b.right <= -9500 + g.right && b.bottom <= -9100 + g.bottom && b.bottom > -9100 + g.bottom * 3 / 4);
        CHECK(abs((int)((b.right - b.left) * 100 / g.bottom) - (int)((a.right - a.left) * 100 / 1080)) <= 1);
    }
    no_rpm = 1; CHECK(shown(1) && rpm == -1 && speed_shown(pace) == 100); no_rpm = 0; // la vitesse reste
    engine = NAN; CHECK(shown(1) && rpm == -1); engine = -1; CHECK(shown(1) && rpm == -1); engine = 5400;
    no_speed = 1; CHECK(shown(0)); no_speed = 0; CHECK(shown(1));
    speed = NAN; CHECK(shown(0)); speed = 1e9f; CHECK(shown(1) && speed_shown(pace) == 999); speed = 27.7778f;
    front = GetDesktopWindow(); CHECK(shown(0)); press(VK_END); CHECK(!menu_open); front = game; CHECK(shown(1)); // jeu en arrière-plan
    no_speed = 1; for (int i = 0; i < 1700; i++) ticker(NULL, 0.016);
    CHECK(!strstr(said, "do not answer")); for (int i = 0; i < 200; i++) ticker(NULL, 0.016);
    CHECK(strstr(said, "do not answer")); no_speed = 0; CHECK(shown(1)); // version du jeu inconnue : le journal le dit
    vise_tick_fn t = ticker; ticker = NULL; Sleep(1200); CHECK(!IsWindowVisible(overlay())); ticker = t; CHECK(shown(1)); // jeu figé

    }
    if (!half || half == 2) {
    // Menu : chaque réglage, ses limites, puis la sauvegarde.
    SetWindowPos(game, NULL, -9000, -9000, 1920, 1080, SWP_NOZORDER | SWP_NOACTIVATE); CHECK(shown(1));
    press(VK_END); CHECK(menu_open && selected == 0);
    press(VK_UP); CHECK(selected == RESET); press(VK_DOWN); CHECK(selected == SHOWN);
    press(VK_LEFT); CHECK(shown(0) && IsWindowVisible(panel())); press(VK_RETURN); CHECK(shown(1));
    go(SIZE_); GetWindowRect(overlay(), &a); press(VK_LEFT); CHECK(opt[SIZE_] == 95); Sleep(60); GetWindowRect(overlay(), &b); CHECK(b.right - b.left < a.right - a.left);
    CHECK(until(VK_LEFT, SIZE_, 50)); CHECK(until(VK_RIGHT, SIZE_, 200)); // touche maintenue
    go(UNIT); hold(VK_RIGHT, 700); CHECK(opt[UNIT] == 1 && speed_shown(27778) == 62); // pas de répétition
    go(ENGINE); press(VK_RIGHT); CHECK(opt[ENGINE] == 0);
    go(COLOUR); press(VK_LEFT); CHECK(opt[COLOUR] == COLOURS - 1); press(VK_RIGHT); CHECK(opt[COLOUR] == 0); press(VK_RIGHT);
    go(BACK); press(VK_LEFT); CHECK(opt[BACK] == 75);
    for (int i = 1; i <= THEMES; i++) { // chaque thème garde ses proportions et reste dans le jeu, même à 200 %
        go(THEME); press(VK_RIGHT); Sleep(60); GetWindowRect(overlay(), &b); int k = i % THEMES;
        CHECK(opt[THEME] == k && b.right - b.left == themes[k].wide * 2 && b.bottom - b.top == themes[k].high * 2);
        CHECK(b.left > -9000 && b.right <= -9000 + 1920 && b.top > -9000 && b.bottom <= -9000 + 1080);
    }
    go(LANGUAGE); press(VK_RIGHT); CHECK(opt[LANGUAGE] == 1); go(THEME);
    press(VK_LEFT); CHECK(opt[THEME] == THEMES - 1); press(VK_LEFT); CHECK(opt[THEME] == 3); // Sport
    // Placement à la souris
    go(SIZE_); CHECK(until(VK_LEFT, SIZE_, 50)); go(PLACE); press(VK_RIGHT); CHECK(!placing && !hooked); CHECK(shown(1) && !frozen);
    GetWindowRect(overlay(), &a); press(VK_RETURN); CHECK(placing && hooked); CHECK(shown(1) && blocked == 5 && frozen == 3); // caméra figée
    GetWindowRect(panel(), &b); CHECK(b.bottom - b.top == HINT_H); // le menu laisse place à l'aide
    push_x = -300; push_y = -200; Sleep(100); GetWindowRect(overlay(), &b);
    CHECK(b.left == a.left - 300 && b.top == a.top - 200 && eaten == 1 && passed != 1); // au pixel près
    press(VK_LEFT); GetWindowRect(overlay(), &b); CHECK(b.left == a.left - 301);
    press(VK_RETURN); CHECK(!placing && !hooked && menu_open && selected == PLACE); // validé
    frozen = 0; ticker(NULL, 0.016); CHECK(!frozen); // caméra rendue au premier tick
    int keep_x = opt[POS_X], keep_y = opt[POS_Y];
    press(VK_RETURN); push_x = -90000; push_y = 90000; Sleep(100); GetWindowRect(overlay(), &b);
    CHECK(opt[POS_X] == 0 && opt[POS_Y] == 10000 && b.left >= -9000 && b.bottom <= -9000 + 1080); // jamais hors du jeu
    press(VK_ESCAPE); CHECK(!placing && !hooked && menu_open && opt[POS_X] == keep_x && opt[POS_Y] == keep_y); // annulé
    press(VK_RETURN); CHECK(hooked); push_x = 50; Sleep(60); front = GetDesktopWindow(); Sleep(100); // Alt+Tab : souris rendue, position gardée
    CHECK(!placing && !hooked && opt[POS_X] == keep_x); front = game; CHECK(shown(1));
    refuse_hook = 1; press(VK_RETURN); hold(VK_UP, 700); CHECK(placing && opt[POS_Y] < keep_y); press(VK_ESCAPE); refuse_hook = 0; // sans souris : flèches
    press(VK_RETURN); CHECK(hooked); refuse_draw = 1; push_x = 5; Sleep(150); CHECK(!hooked); // dessin impossible : souris rendue avant d'attendre
    refuse_draw = 0; Sleep(1100); CHECK(shown(1) && !placing && opt[POS_X] == keep_x && opt[POS_Y] == keep_y);
    go(SIZE_); CHECK(until(VK_RIGHT, SIZE_, 200));
    press(VK_BACK); CHECK(!menu_open);

    vise_plugin_shutdown(&h); CHECK(!overlay() && !panel() && !ticker);
    memset(opt, 0, sizeof opt); CHECK(vise_plugin_init(&h, &info) == VISE_OK); CHECK(shown(1)); // redémarrage : réglages retrouvés
    CHECK(opt[SHOWN] == 1 && opt[THEME] == 3 && opt[LANGUAGE] == 1 && opt[SIZE_] == 200 && opt[POS_X] == keep_x && opt[POS_Y] == keep_y && opt[UNIT] == 1 && opt[ENGINE] == 0 && opt[COLOUR] == 1 && opt[BACK] == 75);
    press(VK_END); go(RESET); press(VK_RETURN); CHECK(opt[SIZE_] == 100 && opt[POS_X] == 10000 && opt[ENGINE] == 1);
    press(VK_ESCAPE); CHECK(!menu_open); vise_plugin_shutdown(&h);
    FILE *f = _wfopen(settings, L"w"); CHECK(f); // fichier abîmé : valeurs de départ
    fputs("[VI Speedometer]\nTaille=99999\nTheme=5\nPositionX=-5\nPositionY=4000\nHorizontal=100\nCouleur=88\nFond=\n", f); fclose(f);
    CHECK(vise_plugin_init(&h, &info) == VISE_OK); CHECK(shown(1));
    CHECK(opt[SIZE_] == 100 && opt[POS_X] == 10000 && opt[POS_Y] == 4000 && opt[COLOUR] == 0 && opt[THEME] == 0 && opt[SHOWN] == 1);
    }
    if (!half || half == 3) { DeleteFileW(settings); defaults(); if (test_lien(&h, &info)) return 1; front = game; }
    vise_plugin_shutdown(&h); CHECK(!overlay() && !ticker); DeleteFileW(settings);
    CHECK(vise_plugin_init(&h, &info) == VISE_OK); CHECK(shown(1)); vise_plugin_shutdown(&h); CHECK(!overlay()); // rechargement
    DestroyWindow(game); DestroyWindow(owner);

    HMODULE m = LoadLibraryW(L"build/VI_Speedometer.asi"); // le vrai fichier livré
    CHECK(m && GetProcAddress(m, "vise_plugin_init") && GetProcAddress(m, "vise_plugin_shutdown") && GetProcAddress(m, "atlas_link_v1"));
    printf("%sOK\n", said);
    return 0;
}
