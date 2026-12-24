// Lit la manette sans rien prendre au jeu : DualSense et DualShock 4 par leur périphérique HID, ouvert en lecture seule et
// partagé (VODKA les lit lui-même, XInput ne les voit pas) ; manettes Xbox par le XInput déjà chargé.
// Repris de VI Spotify Radio (telephone/src/manette.rs), éprouvé en jeu. Un seul fil doit appeler pad_state.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>

enum { PAD_UP = 1, PAD_DOWN = 2, PAD_LEFT = 4, PAD_RIGHT = 8, PAD_OK = 16, PAD_BACK = 32, PAD_R3 = 64, PAD_SONY = 128 }; // PAD_SONY : des boutons viennent d'une manette Sony

static unsigned pad_cross(int up, int right, int down, int left) { // en diagonale, haut et bas l'emportent : jamais deux flèches à la fois
    return up ? PAD_UP : down ? PAD_DOWN : left ? PAD_LEFT : right ? PAD_RIGHT : 0;
}
static int pad_model(const wchar_t *path, int *bluetooth) { // 5 = DualSense, 4 = DualShock 4, 0 = autre
    wchar_t p[260]; const wchar_t *id; wcsncpy(p, path, 259); p[259] = 0; _wcslwr(p);
    *bluetooth = 0;
    if (!(id = wcsstr(p, L"vid_054c"))) { if (!(id = wcsstr(p, L"vid&0002054c"))) return 0; *bluetooth = 1; }
    if (!(id = wcsstr(id, L"pid"))) return 0;
    id += 4;
    return !wcsncmp(id, L"0ce6", 4) || !wcsncmp(id, L"0df2", 4) ? 5 : !wcsncmp(id, L"05c4", 4) || !wcsncmp(id, L"09cc", 4) ? 4 : 0;
}
static int pad_decode(int model, int bluetooth, const uint8_t *r, DWORD n, unsigned *out) { // 0 = rapport sans boutons : garder l'état d'avant
    DWORD at = !n ? 0 : r[0] == 0x01 ? (model == 5 && !bluetooth ? 8 : 5) : !bluetooth ? 0 :
        model == 5 && r[0] == 0x31 ? 9 : model == 4 && r[0] == 0x11 && n > 1 && r[1] & 0x80 ? 7 : 0;
    if (!at || n < at + 2) return 0;
    int hat = r[at] & 15;
    *out = pad_cross(hat == 7 || hat < 2, hat == 2, hat > 2 && hat < 6, hat == 6) | (r[at] & 0x20 ? PAD_OK : 0) | (r[at] & 0x40 ? PAD_BACK : 0) | (r[at + 1] & 0x80 ? PAD_R3 : 0);
    return 1;
}
static unsigned pad_xbox(WORD b) {
    return pad_cross(b & 1, b & 8, b & 2, b & 4) | (b & 0x1000 ? PAD_OK : 0) | (b & 0x2000 ? PAD_BACK : 0) | (b & 0x80 ? PAD_R3 : 0);
}

static struct { HANDLE file, ready; OVERLAPPED io; int waiting, model, bluetooth; unsigned now; DWORD searched; uint8_t report[1024]; } pad; // report plus grand que tout rapport : Windows refuse plus petit
__attribute__((unused)) static void pad_close(void) {
    DWORD n;
    if (pad.waiting) { CancelIoEx(pad.file, &pad.io); GetOverlappedResult(pad.file, &pad.io, &n, TRUE); } // Windows écrit dans report jusque-là
    if (pad.file) CloseHandle(pad.file);
    if (pad.ready) CloseHandle(pad.ready);
    memset(&pad, 0, sizeof pad);
}
static void pad_find(void) {
    RAWINPUTDEVICELIST all[128]; UINT count = 128; UINT n = GetRawInputDeviceList(all, &count, sizeof *all);
    if (n == (UINT)-1) return;
    for (UINT i = 0; i < n; i++) {
        wchar_t path[260]; UINT size = 260; RID_DEVICE_INFO info = {.cbSize = sizeof info}; UINT room = sizeof info; int bluetooth, model;
        if (all[i].dwType != RIM_TYPEHID || GetRawInputDeviceInfoW(all[i].hDevice, RIDI_DEVICENAME, path, &size) + 1 < 2 || !(model = pad_model(path, &bluetooth))) continue;
        if (GetRawInputDeviceInfoW(all[i].hDevice, RIDI_DEVICEINFO, &info, &room) + 1 < 2 || info.hid.usUsagePage != 1 || info.hid.usUsage != 5) continue;
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
        if (f == INVALID_HANDLE_VALUE) continue;
        pad.file = f; pad.model = model; pad.bluetooth = bluetooth;
        if (!(pad.ready = CreateEventW(NULL, TRUE, FALSE, NULL))) pad_close();
        return;
    }
}
static void pad_drain(void) { // tous les rapports arrivés depuis la dernière fois ; ne bloque jamais
    for (int i = 0; i < 64; i++) {
        DWORD n = 0;
        if (!pad.waiting) {
            pad.io = (OVERLAPPED){.hEvent = pad.ready};
            if (!ReadFile(pad.file, pad.report, sizeof pad.report, NULL, &pad.io) && GetLastError() != ERROR_IO_PENDING) { pad_close(); return; } // débranchée
            pad.waiting = 1;
        }
        if (!GetOverlappedResult(pad.file, &pad.io, &n, FALSE)) {
            if (GetLastError() != ERROR_IO_INCOMPLETE) { pad.waiting = 0; pad_close(); }
            return;
        }
        pad.waiting = 0; pad_decode(pad.model, pad.bluetooth, pad.report, n, &pad.now);
    }
}
__attribute__((unused)) static unsigned pad_state(DWORD now) {
    typedef struct { DWORD packet; WORD buttons; BYTE rest[10]; } xstate; // XINPUT_STATE
    static DWORD (WINAPI *get)(DWORD, xstate *); static int slots; unsigned out;
    int look = !pad.searched || now - pad.searched >= 2000; // chercher coûte : toutes les deux secondes
    if (look) {
        if (!pad.file) pad_find();
        pad.searched = now ? now : 1;
        HMODULE x = get ? NULL : GetModuleHandleW(L"xinput1_4.dll");
        if (x) get = (DWORD (WINAPI *)(DWORD, xstate *))(void *)GetProcAddress(x, "XInputGetState");
    }
    if (pad.file) { pad_drain(); if (!pad.file) pad.searched = now ? now : 1; } // perdue : pas de recherche à chaque image
    out = pad.now ? pad.now | PAD_SONY : 0;
    for (DWORD i = 0; get && i < 4; i++) if (look || slots >> i & 1) { // une place vide est lente à lire
        xstate s = {0};
        if (get(i, &s)) slots &= ~(1 << i); else { slots |= 1 << i; out |= pad_xbox(s.buttons); }
    }
    return out;
}
