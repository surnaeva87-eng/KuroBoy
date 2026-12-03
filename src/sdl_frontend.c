#include "gb.h"
#include <SDL2/SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <commdlg.h>
#  include <commctrl.h>
#  include <shellapi.h>
#else
#  include <dirent.h>
#  include <sys/stat.h>
#endif

static const char *button_labels[BTN_COUNT] = {
    "RIGHT", "LEFT", "UP", "DOWN", "A", "B", "SELECT", "START"
};

static const char *effect_labels[EFFECT_COUNT] = {
    "Clean", "LCD Grid", "Scanlines", "Frame Blend"
};

/* ============================================================================
 * Minimalist ROM Scanner & Native Windows Win32 Launcher
 * ========================================================================== */
#define MAX_ROM_ENTRIES 128

typedef struct {
    char label[128];
    char path[512];
    char meta[24];
} RomEntry;

static bool ci_ends_with(const char *s, const char *suffix) {
    size_t ls = strlen(s);
    size_t lsf = strlen(suffix);
    if (ls < lsf) return false;
    const char *tail = s + (ls - lsf);
    for (size_t i = 0; i < lsf; i++) {
        if (tolower((unsigned char)tail[i]) != tolower((unsigned char)suffix[i])) {
            return false;
        }
    }
    return true;
}

static bool is_rom_filename(const char *name) {
    return ci_ends_with(name, ".gb") || ci_ends_with(name, ".gbc");
}

static void add_file_entry(RomEntry *list, int *count, const char *dir,
                           const char *name, size_t size_bytes) {
    if (*count >= MAX_ROM_ENTRIES) return;
    char full[512];
    if (strcmp(dir, ".") == 0) {
        snprintf(full, sizeof(full), "%s", name);
    } else {
        snprintf(full, sizeof(full), "%s/%s", dir, name);
    }
    for (int i = 0; i < *count; i++) {
        if (strcmp(list[i].path, full) == 0) return;
    }
    RomEntry *e = &list[*count];
    snprintf(e->path, sizeof(e->path), "%s", full);
    snprintf(e->label, sizeof(e->label), "%.120s",
             strcmp(dir, ".") == 0 ? name : full);
    snprintf(e->meta, sizeof(e->meta), "%zu KB",
             size_bytes >= 1024U ? (size_bytes / 1024U) : 1U);
    (*count)++;
}

static int cmp_rom_entries(const void *a, const void *b) {
    const RomEntry *ea = (const RomEntry *)a;
    const RomEntry *eb = (const RomEntry *)b;
    return strcmp(ea->label, eb->label);
}

static void scan_dir_roms(RomEntry *list, int *count, const char *dir) {
#ifdef _WIN32
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
            is_rom_filename(fd.cFileName)) {
            size_t sz = ((size_t)fd.nFileSizeHigh << 32) | (size_t)fd.nFileSizeLow;
            add_file_entry(list, count, dir, fd.cFileName, sz);
        }
    } while (FindNextFileA(h, &fd) && *count < MAX_ROM_ENTRIES);
    FindClose(h);
#else
    DIR *dp = opendir(dir);
    if (!dp) return;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL && *count < MAX_ROM_ENTRIES) {
        if (!is_rom_filename(de->d_name)) continue;
        char full[512];
        snprintf(full, sizeof(full), "%s/%s", dir, de->d_name);
        struct stat st;
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
            add_file_entry(list, count, dir, de->d_name, (size_t)st.st_size);
        }
    }
    closedir(dp);
#endif
}

static int build_launcher_entries(RomEntry *list) {
    int count = 0;
    scan_dir_roms(list, &count, ".");
    scan_dir_roms(list, &count, "roms");
    if (count > 1) {
        qsort(list, (size_t)count, sizeof(RomEntry), cmp_rom_entries);
    }
    return count;
}

#ifdef _WIN32
#define IDC_ROM_HINT    1001
#define IDC_ROM_LIST    1002
#define IDC_CHK_DMG     1003
#define IDC_BTN_REFRESH 1004
#define IDC_BTN_OPEN    1005
#define IDC_BTN_PLAY    1006

typedef struct {
    GB_Core   *gb;
    GB_Config *cfg;
    HWND       hwnd_list;
    HWND       hwnd_dmg;
    HWND       hwnd_play;
    HFONT      font;
    RomEntry   entries[MAX_ROM_ENTRIES];
    int        entry_count;
    bool       launched;
} WinLauncherState;

static int win_dpi_px(int px, int dpi) {
    return (px * dpi + 48) / 96;
}

static bool open_native_file_dialog(HWND owner, char *out_path, size_t out_cap) {
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    out_path[0] = '\0';
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = "Game Boy ROMs (*.gb;*.gbc)\0*.gb;*.gbc\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = out_path;
    ofn.nMaxFile    = (DWORD)out_cap;
    ofn.lpstrTitle  = "Open ROM";
    ofn.Flags       = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameA(&ofn) == TRUE;
}

static void win_populate_list(WinLauncherState *st) {
    st->entry_count = build_launcher_entries(st->entries);
    SendMessageA(st->hwnd_list, LVM_DELETEALLITEMS, 0, 0);

    for (int i = 0; i < st->entry_count; i++) {
        LVITEMA item;
        ZeroMemory(&item, sizeof(item));
        item.mask    = LVIF_TEXT;
        item.iItem   = i;
        item.pszText = st->entries[i].label;
        SendMessageA(st->hwnd_list, LVM_INSERTITEMA, 0, (LPARAM)&item);

        LVITEMA sub;
        ZeroMemory(&sub, sizeof(sub));
        sub.iSubItem = 1;
        sub.pszText  = st->entries[i].meta;
        SendMessageA(st->hwnd_list, LVM_SETITEMTEXTA, (WPARAM)i, (LPARAM)&sub);
    }

    if (st->entry_count > 0) {
        LVITEMA sel;
        ZeroMemory(&sel, sizeof(sel));
        sel.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        sel.state     = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageA(st->hwnd_list, LVM_SETITEMSTATE, (WPARAM)0, (LPARAM)&sel);
        EnableWindow(st->hwnd_play, TRUE);
    } else {
        EnableWindow(st->hwnd_play, FALSE);
    }
}

static void win_launch_path(HWND hwnd, WinLauncherState *st, const char *path) {
    st->cfg->force_dmg = (SendMessageA(st->hwnd_dmg, BM_GETCHECK, 0, 0) == BST_CHECKED);
    if (gb_init(st->gb, path, st->cfg->force_dmg)) {
        st->launched = true;
        DestroyWindow(hwnd);
    } else {
        MessageBoxA(hwnd, "Could not load the selected ROM file.",
                    "KuroBoy", MB_OK | MB_ICONERROR);
    }
}

static void win_launch_selected(HWND hwnd, WinLauncherState *st) {
    int idx = (int)SendMessageA(st->hwnd_list, LVM_GETNEXTITEM,
                                (WPARAM)-1, MAKELPARAM(LVNI_SELECTED, 0));
    if (idx < 0 || idx >= st->entry_count) return;
    win_launch_path(hwnd, st, st->entries[idx].path);
}

static LRESULT CALLBACK win_launcher_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WinLauncherState *st = (WinLauncherState *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_NCCREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA *)lParam;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        case WM_CREATE: {
            HDC hdc = GetDC(hwnd);
            int dpi = GetDeviceCaps(hdc, LOGPIXELSX);
            if (dpi <= 0) dpi = 96;
            int font_h = -MulDiv(9, GetDeviceCaps(hdc, LOGPIXELSY), 72);
            ReleaseDC(hwnd, hdc);

            st->font = CreateFontA(
                font_h, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI"
            );

            int cw = win_dpi_px(500, dpi);
            int ch = win_dpi_px(356, dpi);
            RECT wr = { 0, 0, cw, ch };
            DWORD style = (DWORD)GetWindowLongPtrA(hwnd, GWL_STYLE);
            DWORD ex_style = (DWORD)GetWindowLongPtrA(hwnd, GWL_EXSTYLE);
            AdjustWindowRectEx(&wr, style, FALSE, ex_style);

            int ww = wr.right - wr.left;
            int wh = wr.bottom - wr.top;
            int sx = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2;
            int sy = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;
            SetWindowPos(hwnd, NULL, sx, sy, ww, wh, SWP_NOZORDER);

            int pad = win_dpi_px(12, dpi);
            HINSTANCE hInst = (HINSTANCE)GetWindowLongPtrA(hwnd, GWLP_HINSTANCE);

            HWND hint = CreateWindowExA(
                0, "STATIC", "Select a ROM or drag & drop a .gb / .gbc file:",
                WS_CHILD | WS_VISIBLE | SS_LEFT,
                pad, win_dpi_px(10, dpi), cw - pad * 2, win_dpi_px(18, dpi),
                hwnd, (HMENU)(INT_PTR)IDC_ROM_HINT, hInst, NULL
            );

            st->hwnd_list = CreateWindowExA(
                WS_EX_CLIENTEDGE, WC_LISTVIEWA, "",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                pad, win_dpi_px(32, dpi), cw - pad * 2, ch - win_dpi_px(82, dpi),
                hwnd, (HMENU)(INT_PTR)IDC_ROM_LIST, hInst, NULL
            );
            SendMessageA(
                st->hwnd_list, LVM_SETEXTENDEDLISTVIEWSTYLE,
                0, (LPARAM)(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER)
            );

            char col0_title[] = "ROM";
            char col1_title[] = "Size";
            LVCOLUMNA col;
            ZeroMemory(&col, sizeof(col));
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt  = LVCFMT_LEFT;
            col.cx   = cw - pad * 2 - win_dpi_px(96, dpi);
            col.pszText = col0_title;
            SendMessageA(st->hwnd_list, LVM_INSERTCOLUMNA, (WPARAM)0, (LPARAM)&col);

            col.fmt  = LVCFMT_RIGHT;
            col.cx   = win_dpi_px(76, dpi);
            col.pszText = col1_title;
            SendMessageA(st->hwnd_list, LVM_INSERTCOLUMNA, (WPARAM)1, (LPARAM)&col);

            int row_y = ch - win_dpi_px(38, dpi);
            int btn_h = win_dpi_px(26, dpi);

            st->hwnd_dmg = CreateWindowExA(
                0, "BUTTON", "Force DMG",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                pad, row_y + win_dpi_px(3, dpi), win_dpi_px(104, dpi), win_dpi_px(20, dpi),
                hwnd, (HMENU)(INT_PTR)IDC_CHK_DMG, hInst, NULL
            );
            if (st->cfg->force_dmg) {
                SendMessageA(st->hwnd_dmg, BM_SETCHECK, BST_CHECKED, 0);
            }

            HWND btn_ref = CreateWindowExA(
                0, "BUTTON", "Refresh",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                cw - win_dpi_px(266, dpi), row_y, win_dpi_px(78, dpi), btn_h,
                hwnd, (HMENU)(INT_PTR)IDC_BTN_REFRESH, hInst, NULL
            );
            HWND btn_open = CreateWindowExA(
                0, "BUTTON", "Open...",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                cw - win_dpi_px(182, dpi), row_y, win_dpi_px(82, dpi), btn_h,
                hwnd, (HMENU)(INT_PTR)IDC_BTN_OPEN, hInst, NULL
            );
            st->hwnd_play = CreateWindowExA(
                0, "BUTTON", "Play",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                cw - win_dpi_px(94, dpi), row_y, win_dpi_px(82, dpi), btn_h,
                hwnd, (HMENU)(INT_PTR)IDC_BTN_PLAY, hInst, NULL
            );

            if (st->font) {
                SendMessageA(hint,          WM_SETFONT, (WPARAM)st->font, TRUE);
                SendMessageA(st->hwnd_list, WM_SETFONT, (WPARAM)st->font, TRUE);
                SendMessageA(st->hwnd_dmg,  WM_SETFONT, (WPARAM)st->font, TRUE);
                SendMessageA(btn_ref,       WM_SETFONT, (WPARAM)st->font, TRUE);
                SendMessageA(btn_open,      WM_SETFONT, (WPARAM)st->font, TRUE);
                SendMessageA(st->hwnd_play, WM_SETFONT, (WPARAM)st->font, TRUE);
            }

            DragAcceptFiles(hwnd, TRUE);
            win_populate_list(st);
            SetFocus(st->entry_count > 0 ? st->hwnd_list : btn_open);
            return 0;
        }
        case WM_DROPFILES: {
            HDROP hDrop = (HDROP)wParam;
            char dropped[512];
            if (DragQueryFileA(hDrop, 0, dropped, sizeof(dropped)) > 0) {
                win_launch_path(hwnd, st, dropped);
            }
            DragFinish(hDrop);
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDC_CHK_DMG) {
                st->cfg->force_dmg = (SendMessageA(st->hwnd_dmg, BM_GETCHECK, 0, 0) == BST_CHECKED);
            } else if (id == IDC_BTN_REFRESH) {
                win_populate_list(st);
            } else if (id == IDC_BTN_OPEN) {
                char chosen[512];
                if (open_native_file_dialog(hwnd, chosen, sizeof(chosen))) {
                    win_launch_path(hwnd, st, chosen);
                }
            } else if (id == IDC_BTN_PLAY || id == IDOK) {
                win_launch_selected(hwnd, st);
            } else if (id == IDCANCEL) {
                st->launched = false;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_NOTIFY: {
            NMHDR *nm = (NMHDR *)lParam;
            if (nm && nm->idFrom == IDC_ROM_LIST &&
                (nm->code == (UINT)NM_DBLCLK || nm->code == (UINT)LVN_ITEMACTIVATE)) {
                win_launch_selected(hwnd, st);
            }
            return 0;
        }
        case WM_CLOSE:
            st->launched = false;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (st && st->font) {
                DeleteObject(st->font);
                st->font = NULL;
            }
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
}

static bool run_rom_launcher(SDL_Window *window, GB_Core *gb, GB_Config *cfg) {
    (void)window;

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC  = ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    HINSTANCE hInst = GetModuleHandleA(NULL);
    const char *cls_name = "KuroBoyLauncherWnd";
    WNDCLASSEXA existing;
    ZeroMemory(&existing, sizeof(existing));
    existing.cbSize = sizeof(existing);

    if (!GetClassInfoExA(hInst, cls_name, &existing)) {
        WNDCLASSEXA wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = win_launcher_wndproc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursorA(NULL, MAKEINTRESOURCEA(32512));
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = cls_name;
        if (!RegisterClassExA(&wc)) {
            return false;
        }
    }

    WinLauncherState st;
    ZeroMemory(&st, sizeof(st));
    st.gb  = gb;
    st.cfg = cfg;

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    HWND hwnd = CreateWindowExA(
        0, cls_name, "KuroBoy - Select ROM", style,
        CW_USEDEFAULT, CW_USEDEFAULT, 520, 390,
        NULL, NULL, hInst, &st
    );
    if (!hwnd) {
        return false;
    }

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_F5) {
            win_populate_list(&st);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            st.launched = false;
            DestroyWindow(hwnd);
            continue;
        }
        if (!IsDialogMessageA(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    MSG drain;
    while (PeekMessageA(&drain, NULL, 0, 0, PM_REMOVE)) { }
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    return st.launched;
}
#else
static bool run_rom_launcher(SDL_Window *window, GB_Core *gb, GB_Config *cfg) {
    SDL_SetWindowSize(window, 520, 320);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SetWindowTitle(window, "KuroBoy - Drop a .gb / .gbc ROM onto this window");
    SDL_ShowWindow(window);

    SDL_Renderer *r = SDL_GetRenderer(window);
    SDL_Event ev;
    while (true) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) return false;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
                return false;
            }
            if (ev.type == SDL_DROPFILE) {
                char *dropped = ev.drop.file;
                if (dropped) {
                    bool ok = gb_init(gb, dropped, cfg->force_dmg);
                    SDL_free(dropped);
                    if (ok) return true;
                }
            }
        }
        if (r) {
            SDL_SetRenderDrawColor(r, 18, 22, 30, 255);
            SDL_RenderClear(r);
            SDL_RenderPresent(r);
        }
        SDL_Delay(16);
    }
}
#endif

/* ============================================================================
 * Keymap, Audio, Video Post-Processing
 * ========================================================================== */
typedef struct {
    SDL_Scancode buttons[BTN_COUNT];
    SDL_Scancode turbo;
    SDL_Scancode pause;
    SDL_Scancode mute;
    SDL_Scancode palette;
    SDL_Scancode remap;
    SDL_Scancode rewind;
    SDL_Scancode effect;
    SDL_Scancode save;
    SDL_Scancode slot_next;
    SDL_Scancode load;
    SDL_Scancode screenshot;
    SDL_Scancode frame_step;
    SDL_Scancode reset;
    SDL_Scancode quit;
} KeyMap;

static SDL_Scancode parse_scancode(const char *name, SDL_Scancode fallback) {
    if (!name || !name[0]) return fallback;
    SDL_Scancode sc = SDL_GetScancodeFromName(name);
    return (sc != SDL_SCANCODE_UNKNOWN) ? sc : fallback;
}

static void resolve_keymap(const GB_Config *cfg, KeyMap *km) {
    km->buttons[BTN_RIGHT]  = parse_scancode(cfg->key_buttons[BTN_RIGHT],  SDL_SCANCODE_RIGHT);
    km->buttons[BTN_LEFT]   = parse_scancode(cfg->key_buttons[BTN_LEFT],   SDL_SCANCODE_LEFT);
    km->buttons[BTN_UP]     = parse_scancode(cfg->key_buttons[BTN_UP],     SDL_SCANCODE_UP);
    km->buttons[BTN_DOWN]   = parse_scancode(cfg->key_buttons[BTN_DOWN],   SDL_SCANCODE_DOWN);
    km->buttons[BTN_A]      = parse_scancode(cfg->key_buttons[BTN_A],      SDL_SCANCODE_X);
    km->buttons[BTN_B]      = parse_scancode(cfg->key_buttons[BTN_B],      SDL_SCANCODE_Z);
    km->buttons[BTN_SELECT] = parse_scancode(cfg->key_buttons[BTN_SELECT], SDL_SCANCODE_RSHIFT);
    km->buttons[BTN_START]  = parse_scancode(cfg->key_buttons[BTN_START],  SDL_SCANCODE_RETURN);

    km->turbo      = parse_scancode(cfg->key_turbo,      SDL_SCANCODE_TAB);
    km->pause      = parse_scancode(cfg->key_pause,      SDL_SCANCODE_P);
    km->mute       = parse_scancode(cfg->key_mute,       SDL_SCANCODE_M);
    km->palette    = parse_scancode(cfg->key_palette,    SDL_SCANCODE_F1);
    km->remap      = parse_scancode(cfg->key_remap,      SDL_SCANCODE_F2);
    km->rewind     = parse_scancode(cfg->key_rewind,     SDL_SCANCODE_BACKSPACE);
    km->effect     = parse_scancode(cfg->key_effect,     SDL_SCANCODE_F4);
    km->save       = parse_scancode(cfg->key_save,       SDL_SCANCODE_F5);
    km->slot_next  = parse_scancode(cfg->key_slot_next,  SDL_SCANCODE_F6);
    km->load       = parse_scancode(cfg->key_load,       SDL_SCANCODE_F8);
    km->screenshot = parse_scancode(cfg->key_screenshot, SDL_SCANCODE_F12);
    km->frame_step = parse_scancode(cfg->key_frame_step, SDL_SCANCODE_PERIOD);
    km->reset      = parse_scancode(cfg->key_reset,      SDL_SCANCODE_R);
    km->quit       = parse_scancode(cfg->key_quit,       SDL_SCANCODE_ESCAPE);
}

static void sdl_audio_callback(void *userdata, Uint8 *stream, int len) {
    GB_Core *gb = (GB_Core *)userdata;
    size_t req_frames = (size_t)len / (sizeof(int16_t) * 2U);
    int16_t *out = (int16_t *)stream;

    size_t got = apu_ring_read(&gb->apu, out, req_frames);
    if (got < req_frames) {
        int16_t last_l = got > 0 ? out[(got - 1U) * 2U] : 0;
        int16_t last_r = got > 0 ? out[(got - 1U) * 2U + 1U] : 0;
        for (size_t i = got; i < req_frames; i++) {
            out[i * 2U]      = last_l;
            out[i * 2U + 1U] = last_r;
        }
    }
}

static void save_bmp_screenshot(const GB_Core *gb) {
    char filename[128];
    unsigned long ts = (unsigned long)time(NULL);
    snprintf(filename, sizeof(filename), "shot_%lu.bmp", ts);

    SDL_Surface *surf = SDL_CreateRGBSurfaceFrom(
        (void *)gb->ppu.framebuffer,
        GB_SCREEN_W, GB_SCREEN_H,
        32, GB_SCREEN_W * (int)sizeof(uint32_t),
        0x00FF0000U, 0x0000FF00U, 0x000000FFU, 0xFF000000U
    );
    if (surf) {
        SDL_SaveBMP(surf, filename);
        SDL_FreeSurface(surf);
    }
}

GB_INLINE uint32_t scale_rgb_75(uint32_t px) {
    uint32_t r = ((px >> 16) & 0xFFU) * 3U >> 2;
    uint32_t g = ((px >> 8)  & 0xFFU) * 3U >> 2;
    uint32_t b = (px & 0xFFU) * 3U >> 2;
    return 0xFF000000U | (r << 16) | (g << 8) | b;
}

GB_INLINE uint32_t blend_rgb_50(uint32_t a, uint32_t b) {
    uint32_t avg = (((a ^ b) & 0xFEFEFEU) >> 1) + (a & b & 0xFFFFFFU);
    return 0xFF000000U | avg;
}

static void render_postprocess_2x(const uint32_t *src, uint32_t *dst2x, Video_Effect effect) {
    const int dst_w = GB_SCREEN_W * 2;
    for (int y = 0; y < GB_SCREEN_H; y++) {
        const uint32_t *srow = &src[y * GB_SCREEN_W];
        uint32_t *drow0 = &dst2x[(y * 2) * dst_w];
        uint32_t *drow1 = &dst2x[(y * 2 + 1) * dst_w];
        for (int x = 0; x < GB_SCREEN_W; x++) {
            uint32_t c = srow[x];
            uint32_t dim = scale_rgb_75(c);
            drow0[x * 2] = c;
            if (effect == EFFECT_LCD_GRID) {
                drow0[x * 2 + 1] = dim;
                drow1[x * 2]     = dim;
                drow1[x * 2 + 1] = dim;
            } else { /* EFFECT_SCANLINES */
                drow0[x * 2 + 1] = c;
                drow1[x * 2]     = dim;
                drow1[x * 2 + 1] = dim;
            }
        }
    }
}

static SDL_Rect compute_aspect_rect(int win_w, int win_h) {
    const double target_aspect = (double)GB_SCREEN_W / (double)GB_SCREEN_H;
    double win_aspect = (double)win_w / (double)(win_h > 0 ? win_h : 1);
    SDL_Rect r;
    if (win_aspect > target_aspect) {
        r.h = win_h;
        r.w = (int)((double)win_h * target_aspect);
        r.x = (win_w - r.w) / 2;
        r.y = 0;
    } else {
        r.w = win_w;
        r.h = (int)((double)win_w / target_aspect);
        r.x = 0;
        r.y = (win_h - r.h) / 2;
    }
    return r;
}

static void handle_controller_button(GB_Core *gb, Uint8 btn, bool down) {
    switch (btn) {
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: joypad_set_button(gb, BTN_RIGHT, down); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  joypad_set_button(gb, BTN_LEFT, down); break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:    joypad_set_button(gb, BTN_UP, down); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:  joypad_set_button(gb, BTN_DOWN, down); break;
        case SDL_CONTROLLER_BUTTON_A:          joypad_set_button(gb, BTN_A, down); break;
        case SDL_CONTROLLER_BUTTON_B:
        case SDL_CONTROLLER_BUTTON_X:          joypad_set_button(gb, BTN_B, down); break;
        case SDL_CONTROLLER_BUTTON_BACK:       joypad_set_button(gb, BTN_SELECT, down); break;
        case SDL_CONTROLLER_BUTTON_START:      joypad_set_button(gb, BTN_START, down); break;
        default: break;
    }
}

typedef enum {
    GAME_EXIT_QUIT = 0,
    GAME_EXIT_LAUNCHER,
    GAME_EXIT_DROPPED_ROM
} GameLoopExit;

static GameLoopExit run_game_session(SDL_Window *window, SDL_Renderer *renderer,
                                     SDL_Texture *tex_1x, SDL_Texture *tex_2x,
                                     GB_Core *gb, GB_Config *cfg,
                                     uint32_t *prev_frame, uint32_t *blend_frame, uint32_t *post_2x) {
    gb->ppu.dmg_preset = cfg->palette;
    gb->apu.master_gain = (float)cfg->volume_pct / 100.0f;

    bool auto_resumed = false;
    if (gb->cart.state_prefix[0]) {
        auto_resumed = gb_load_state(gb, -1);
    }
    gb->ppu.dmg_preset = cfg->palette;
    gb->apu.master_gain = (float)cfg->volume_pct / 100.0f;

    SDL_SetWindowSize(window, GB_SCREEN_W * cfg->scale, GB_SCREEN_H * cfg->scale);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);

    /* Preallocate zero-allocation Rewind Ring Buffer */
    GB_Snapshot *rewind_ring = NULL;
    size_t rewind_head = 0, rewind_count = 0, frame_counter = 0;
    if (cfg->rewind_enabled) {
        rewind_ring = (GB_Snapshot *)calloc(REWIND_SLOTS, sizeof(GB_Snapshot));
        if (rewind_ring && gb->cart.ram_size > 0U) {
            for (size_t i = 0; i < REWIND_SLOTS; i++) {
                rewind_ring[i].cart_ram = (uint8_t *)malloc(gb->cart.ram_size);
            }
        }
    }

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq     = APU_SAMPLE_RATE;
    want.format   = AUDIO_S16SYS;
    want.channels = 2;
    want.samples  = 512;
    want.callback = sdl_audio_callback;
    want.userdata = gb;

    SDL_AudioDeviceID audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (audio_dev != 0) SDL_PauseAudioDevice(audio_dev, 0);

    SDL_GameController *pad = NULL;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (SDL_IsGameController(i)) {
            pad = SDL_GameControllerOpen(i);
            if (pad) break;
        }
    }

    KeyMap km;
    resolve_keymap(cfg, &km);

    GameLoopExit exit_reason = GAME_EXIT_QUIT;
    bool running = true;
    bool paused = false;
    bool turbo = false;
    bool rewinding = false;
    bool step_once = false;
    int save_slot = 0;
    int remap_step = -1;

    const Uint64 perf_freq = SDL_GetPerformanceFrequency();
    const double frame_period = 1.0 / 59.7275;
    Uint64 next_frame_tick = SDL_GetPerformanceCounter();
    Uint64 last_save_tick = next_frame_tick;
    Uint64 fps_tick = next_frame_tick;
    int fps_frames = 0;
    double measured_fps = 59.7;
    char status_hint[32] = "";
    Uint64 status_hint_until = 0;
    if (auto_resumed) {
        snprintf(status_hint, sizeof(status_hint), "RESUMED");
        status_hint_until = next_frame_tick + perf_freq * 2U;
    }

    SDL_Event ev;
    while (running) {
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_QUIT:
                    running = false;
                    exit_reason = GAME_EXIT_QUIT;
                    break;
                case SDL_DROPFILE: {
                    char *dropped = ev.drop.file;
                    if (dropped) {
                        if (audio_dev != 0) SDL_PauseAudioDevice(audio_dev, 1);
                        if (gb->cart.state_prefix[0]) {
                            gb_save_state(gb, -1);
                        }
                        mbc_save_ram(gb);
                        gb_destroy(gb);
                        if (gb_init(gb, dropped, cfg->force_dmg)) {
                            SDL_free(dropped);
                            running = false;
                            exit_reason = GAME_EXIT_DROPPED_ROM;
                            break;
                        }
                        SDL_free(dropped);
                        running = false;
                        exit_reason = GAME_EXIT_LAUNCHER;
                    }
                    break;
                }
                case SDL_KEYDOWN: {
                    if (ev.key.repeat) break;
                    SDL_Scancode sc = ev.key.keysym.scancode;

                    /* Interactive Live Key Remapping Wizard */
                    if (remap_step >= 0) {
                        if (sc == SDL_SCANCODE_ESCAPE) {
                            remap_step = -1;
                        } else {
                            const char *kname = SDL_GetScancodeName(sc);
                            if (kname && kname[0]) {
                                snprintf(cfg->key_buttons[remap_step], 32, "%s", kname);
                                remap_step++;
                                if (remap_step >= BTN_COUNT) {
                                    remap_step = -1;
                                    resolve_keymap(cfg, &km);
                                    config_save(cfg, NULL);
                                }
                            }
                        }
                        break;
                    }

                    if (sc == SDL_SCANCODE_F9) {
                        running = false;
                        exit_reason = GAME_EXIT_LAUNCHER;
                        break;
                    }

                    for (int b = 0; b < BTN_COUNT; b++) {
                        if (sc == km.buttons[b]) joypad_set_button(gb, (GB_Button)b, true);
                    }
                    if (sc == km.turbo)      turbo = true;
                    if (sc == km.rewind)     rewinding = true;
                    if (sc == km.pause)      paused = !paused;
                    if (sc == km.mute)       gb->apu.muted = !gb->apu.muted;
                    if (sc == km.palette)    ppu_cycle_dmg_palette(gb);
                    if (sc == km.effect)     cfg->effect = (Video_Effect)((cfg->effect + 1) % EFFECT_COUNT);
                    if (sc == km.remap)      remap_step = 0;
                    if (sc == km.save) {
                        if (gb_save_state(gb, save_slot)) {
                            snprintf(status_hint, sizeof(status_hint), "SAVED S%d", save_slot);
                            status_hint_until = SDL_GetPerformanceCounter() + perf_freq * 2U;
                        }
                    }
                    if (sc == km.load) {
                        if (gb_load_state(gb, save_slot)) {
                            snprintf(status_hint, sizeof(status_hint), "LOADED S%d", save_slot);
                            status_hint_until = SDL_GetPerformanceCounter() + perf_freq * 2U;
                        }
                    }
                    if (sc == km.slot_next)  save_slot = (save_slot + 1) % 5;
                    if (sc == km.screenshot) save_bmp_screenshot(gb);
                    if (sc == km.frame_step && paused) step_once = true;
                    if (sc == km.reset) {
                        gb_reset(gb);
                        rewind_count = 0;
                        snprintf(status_hint, sizeof(status_hint), "RESET");
                        status_hint_until = SDL_GetPerformanceCounter() + perf_freq * 2U;
                    }
                    if (sc == km.quit)       { running = false; exit_reason = GAME_EXIT_QUIT; }
                    break;
                }
                case SDL_KEYUP: {
                    SDL_Scancode sc = ev.key.keysym.scancode;
                    for (int b = 0; b < BTN_COUNT; b++) {
                        if (sc == km.buttons[b]) joypad_set_button(gb, (GB_Button)b, false);
                    }
                    if (sc == km.turbo)  turbo = false;
                    if (sc == km.rewind) rewinding = false;
                    break;
                }
                case SDL_CONTROLLERBUTTONDOWN:
                    handle_controller_button(gb, ev.cbutton.button, true);
                    break;
                case SDL_CONTROLLERBUTTONUP:
                    handle_controller_button(gb, ev.cbutton.button, false);
                    break;
                case SDL_CONTROLLERAXISMOTION: {
                    Sint16 v = ev.caxis.value;
                    int dz = cfg->gamepad_deadzone;
                    if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
                        joypad_set_button(gb, BTN_LEFT,  v < -dz);
                        joypad_set_button(gb, BTN_RIGHT, v > dz);
                    } else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
                        joypad_set_button(gb, BTN_UP,   v < -dz);
                        joypad_set_button(gb, BTN_DOWN, v > dz);
                    }
                    break;
                }
                case SDL_CONTROLLERDEVICEADDED:
                    if (!pad && SDL_IsGameController(ev.cdevice.which)) {
                        pad = SDL_GameControllerOpen(ev.cdevice.which);
                    }
                    break;
                case SDL_CONTROLLERDEVICEREMOVED:
                    if (pad && ev.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad))) {
                        SDL_GameControllerClose(pad);
                        pad = NULL;
                    }
                    break;
                default:
                    break;
            }
        }

        if (!running) break;

        if (remap_step < 0) {
            if (rewinding && rewind_ring && rewind_count > 0U) {
                rewind_head = (rewind_head == 0U) ? (REWIND_SLOTS - 1U) : (rewind_head - 1U);
                rewind_count--;
                gb_restore_snapshot(gb, &rewind_ring[rewind_head]);
                gb_run_frame(gb);
            } else if (!paused || step_once) {
                step_once = false;
                if (cfg->effect == EFFECT_FRAME_BLEND) {
                    memcpy(prev_frame, gb->ppu.framebuffer, GB_FRAME_PIXELS * sizeof(uint32_t));
                }
                int subframes = turbo ? 4 : 1;
                for (int f = 0; f < subframes; f++) {
                    gb_run_frame(gb);
                    if (rewind_ring && (frame_counter % REWIND_INTERVAL) == 0U) {
                        gb_capture_snapshot(gb, &rewind_ring[rewind_head]);
                        rewind_head = (rewind_head + 1U) % REWIND_SLOTS;
                        if (rewind_count < REWIND_SLOTS) rewind_count++;
                    }
                    frame_counter++;
                }
            }
        }

        int out_w = 0, out_h = 0;
        SDL_GetRendererOutputSize(renderer, &out_w, &out_h);
        SDL_Rect dst = compute_aspect_rect(out_w, out_h);

        SDL_SetRenderDrawColor(renderer, 11, 14, 20, 255);
        SDL_RenderClear(renderer);

        if (cfg->effect == EFFECT_LCD_GRID || cfg->effect == EFFECT_SCANLINES) {
            render_postprocess_2x(gb->ppu.framebuffer, post_2x, cfg->effect);
            SDL_UpdateTexture(tex_2x, NULL, post_2x, (GB_SCREEN_W * 2) * (int)sizeof(uint32_t));
            SDL_RenderCopy(renderer, tex_2x, NULL, &dst);
        } else if (cfg->effect == EFFECT_FRAME_BLEND) {
            for (size_t i = 0; i < GB_FRAME_PIXELS; i++) {
                blend_frame[i] = blend_rgb_50(gb->ppu.framebuffer[i], prev_frame[i]);
            }
            SDL_UpdateTexture(tex_1x, NULL, blend_frame, GB_SCREEN_W * (int)sizeof(uint32_t));
            SDL_RenderCopy(renderer, tex_1x, NULL, &dst);
        } else {
            SDL_UpdateTexture(tex_1x, NULL, gb->ppu.framebuffer, GB_SCREEN_W * (int)sizeof(uint32_t));
            SDL_RenderCopy(renderer, tex_1x, NULL, &dst);
        }
        SDL_RenderPresent(renderer);

        fps_frames++;
        Uint64 now = SDL_GetPerformanceCounter();
        double fps_dt = (double)(now - fps_tick) / (double)perf_freq;
        if (fps_dt >= 0.4 || remap_step >= 0 || status_hint_until > now) {
            if (fps_dt >= 0.4) {
                measured_fps = (double)fps_frames / fps_dt;
                fps_frames = 0;
                fps_tick = now;
            }
            if (status_hint_until != 0 && now >= status_hint_until) {
                status_hint[0] = '\0';
                status_hint_until = 0;
            }
            char title[224];
            if (remap_step >= 0) {
                snprintf(title, sizeof(title),
                         "[REMAP] Press key for: %s (Esc to cancel)",
                         button_labels[remap_step]);
            } else {
                snprintf(title, sizeof(title),
                         "%s [%s] | %.1f FPS | %s | Slot %d | F9: ROMs%s%s%s%s",
                         gb->cart.title[0] ? gb->cart.title : "Game Boy",
                         gb->cgb_mode ? "CGB" : "DMG",
                         measured_fps,
                         effect_labels[cfg->effect],
                         save_slot,
                         paused ? " | PAUSED" : "",
                         rewinding ? " | REWIND" : "",
                         status_hint[0] ? " | " : "",
                         status_hint);
            }
            SDL_SetWindowTitle(window, title);
        }

        if ((double)(now - last_save_tick) / (double)perf_freq >= 5.0) {
            mbc_save_ram(gb);
            last_save_tick = now;
        }

        if (!turbo) {
            size_t avail = apu_ring_available(&gb->apu);
            double drift_adjust = 0.0;
            if (!paused && !rewinding && audio_dev != 0) {
                if (avail > 2400U) drift_adjust = 0.0008;
                else if (avail < 800U) drift_adjust = -0.0008;
            }

            next_frame_tick += (Uint64)((frame_period + drift_adjust) * (double)perf_freq);
            now = SDL_GetPerformanceCounter();

            if (now < next_frame_tick) {
                double rem_ms = ((double)(next_frame_tick - now) * 1000.0) / (double)perf_freq;
                if (rem_ms > 2.0) SDL_Delay((Uint32)(rem_ms - 1.5));
                while (SDL_GetPerformanceCounter() < next_frame_tick) { }
            } else if ((double)(now - next_frame_tick) / (double)perf_freq > 0.1) {
                next_frame_tick = now;
            }
        } else {
            next_frame_tick = SDL_GetPerformanceCounter();
        }
    }

    if (audio_dev != 0) SDL_CloseAudioDevice(audio_dev);
    if (exit_reason != GAME_EXIT_DROPPED_ROM && gb->cart.rom) {
        if (gb->cart.state_prefix[0]) {
            gb_save_state(gb, -1);
        }
        mbc_save_ram(gb);
    }

    if (rewind_ring) {
        for (size_t i = 0; i < REWIND_SLOTS; i++) free(rewind_ring[i].cart_ram);
        free(rewind_ring);
    }
    if (pad) SDL_GameControllerClose(pad);
    return exit_reason;
}

int sdl_frontend_run(GB_Core *gb, const GB_Config *in_cfg) {
    GB_Config cfg = *in_cfg;
    if (cfg.scale < 1) cfg.scale = 4;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

    int init_w = gb->cart.rom ? (GB_SCREEN_W * cfg.scale) : 660;
    int init_h = gb->cart.rom ? (GB_SCREEN_H * cfg.scale) : 460;

    Uint32 win_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
                       (gb->cart.rom ? 0U : SDL_WINDOW_HIDDEN);

    SDL_Window *window = SDL_CreateWindow(
        "KuroBoy",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        init_w, init_h,
        win_flags
    );
    if (!window) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    Uint32 rend_flags = SDL_RENDERER_ACCELERATED | (cfg.vsync ? SDL_RENDERER_PRESENTVSYNC : 0U);
    SDL_Renderer *renderer = SDL_CreateRenderer(window, -1, rend_flags);
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }

    SDL_Texture *tex_1x = SDL_CreateTexture(
        renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
        GB_SCREEN_W, GB_SCREEN_H
    );
    SDL_Texture *tex_2x = SDL_CreateTexture(
        renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
        GB_SCREEN_W * 2, GB_SCREEN_H * 2
    );

    uint32_t *prev_frame  = (uint32_t *)calloc(GB_FRAME_PIXELS, sizeof(uint32_t));
    uint32_t *blend_frame = (uint32_t *)calloc(GB_FRAME_PIXELS, sizeof(uint32_t));
    uint32_t *post_2x     = (uint32_t *)calloc((size_t)(GB_FRAME_PIXELS * 4), sizeof(uint32_t));

    while (true) {
        if (!gb->cart.rom) {
            SDL_HideWindow(window);
            if (!run_rom_launcher(window, gb, &cfg)) {
                break;
            }
            SDL_ShowWindow(window);
        }

        GameLoopExit ex = run_game_session(
            window, renderer, tex_1x, tex_2x, gb, &cfg,
            prev_frame, blend_frame, post_2x
        );
        if (ex == GAME_EXIT_QUIT) {
            break;
        }
        if (ex == GAME_EXIT_LAUNCHER) {
            mbc_save_ram(gb);
            gb_destroy(gb);
        }
        /* If GAME_EXIT_DROPPED_ROM, gb already holds newly loaded ROM */
    }

    free(prev_frame);
    free(blend_frame);
    free(post_2x);
    SDL_DestroyTexture(tex_1x);
    SDL_DestroyTexture(tex_2x);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
