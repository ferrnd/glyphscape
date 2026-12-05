/* Glyphscape: turns an image into an ASCII wallpaper behind the desktop icons, with optional
   motion and cursor effects. Plain Win32 + GDI; GDI+ is used only to decode the image.

   The ASCII image is drawn once into a memory bitmap. Motion only moves pieces of that finished
   image around, and cursor effects repaint just the cells they touch, so a still wallpaper costs
   nothing and an animated one stays cheap. */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

/* GDI+ flat API: only what is needed to decode and shrink an image. */
typedef struct { UINT32 version; void *callback; BOOL noThread, noCodecs; } GpInput;
int WINAPI GdiplusStartup(ULONG_PTR *token, const GpInput *in, void *out);
int WINAPI GdipLoadImageFromFile(const WCHAR *file, void **image);
int WINAPI GdipGetImageWidth(void *image, UINT *w);
int WINAPI GdipGetImageHeight(void *image, UINT *h);
int WINAPI GdipCreateFromHDC(HDC dc, void **graphics);
int WINAPI GdipSetInterpolationMode(void *graphics, int mode);
int WINAPI GdipSetPixelOffsetMode(void *graphics, int mode);
int WINAPI GdipDrawImageRectRect(void *graphics, void *image, float dx, float dy, float dw, float dh,
                                 float sx, float sy, float sw, float sh, int unit, void *attr, void *cb, void *data);
int WINAPI GdipDeleteGraphics(void *graphics);
int WINAPI GdipDisposeImage(void *image);

/* ---- options ---------------------------------------------------------------------------- */

static const int COLUMNS[] = { 80, 120, 160, 200, 240, 320 };
static const WCHAR *SET_NAMES[] = { L"Classic", L"Binary 01", L"Blocks", L"Dense" };
static const WCHAR *SETS[] = {      /* darkest first, same presets as ASCII Video Studio */
    L" .:-=+*xoX#%@",
    L" 01",
    L" \x2591\x2592\x2593\x2588",
    L" .'`^\",:;Il!i><~+_-?][}{1)(|\\/tfjrxnuvczXYUJCLQ0OZmwqpdbkhao*#MW&8%B@$",
};
static const WCHAR *MOTIONS[] = { L"Still", L"Sway", L"Wave", L"Wobble", L"Breathe", L"Glitch" };
static const WCHAR *MOUSES[] = { L"Off", L"Wind", L"Wake", L"Repel" };
#define COUNT(a) (int)(sizeof(a) / sizeof(*a))

enum { FRAME_MS = 83, CURSOR_MS = 33, STRIP = 3, COL_STRIP = 8, MAX_TRAIL = 400 };
enum { CMD_QUIT = 1, CMD_ON, CMD_CHOOSE, CMD_GLOW, CMD_COLS = 100, CMD_SET = 200, CMD_MOTION = 300, CMD_MOUSE = 400 };

/* Settings live in HKCU\Software\Glyphscape. */
static const WCHAR KEY[] = L"Software\\Glyphscape";
static int on, glow, columns, charset, motion, mouse;
static WCHAR image[MAX_PATH];

static int get_int(const WCHAR *name, int fallback, int max)
{
    DWORD v, size = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, KEY, name, RRF_RT_REG_DWORD, NULL, &v, &size)) return fallback;
    return (int)v < 0 || (int)v > max ? fallback : (int)v;
}
static void set_int(const WCHAR *name, int v) { RegSetKeyValueW(HKEY_CURRENT_USER, KEY, name, REG_DWORD, &v, sizeof v); }

/* ---- state ------------------------------------------------------------------------------ */

static HINSTANCE inst;
static HWND tray, wall;
static NOTIFYICONDATAW nid;
static UINT taskbar_created;

static HDC mem, back, frame, mid, blur;           /* image, composed frame, motion frame, passes */
static HBITMAP mem_b, back_b, frame_b, mid_b, blur_b;
static HFONT font;
static int W, H, cw, ch, cols, rows;
static WCHAR *chars; static COLORREF *fg, *bg;  /* one character and two colours per cell */
static const WCHAR *ramp;
static double t;
static UINT motion_due;
static int glitch_frames;

static unsigned seed = 1;
static unsigned rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static double rndf(void) { return (rnd() >> 8) / 16777216.0; }

static double clampd(double v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static COLORREF rgb(double r, double g, double b) { return RGB((int)clampd(r), (int)clampd(g), (int)clampd(b)); }

static HDC buffer(HBITMAP *bmp)
{
    HDC screen = GetDC(wall), dc = CreateCompatibleDC(screen);
    *bmp = CreateCompatibleBitmap(screen, W, H);
    ReleaseDC(wall, screen);
    SelectObject(dc, *bmp);
    return dc;
}
static void free_buffer(HDC *dc, HBITMAP bmp) { if (*dc) { DeleteDC(*dc); DeleteObject(bmp); *dc = NULL; } }

static void present(void)
{
    HDC dc = GetDC(wall);
    BitBlt(dc, 0, 0, W, H, back ? back : mem, 0, 0, SRCCOPY);
    ReleaseDC(wall, dc);
}

/* ---- image to ASCII --------------------------------------------------------------------- */

/* How much of a cell each ramp character covers, measured by drawing it white on black. */
static void coverage(double *cov, int n)
{
    SetTextColor(mem, 0xFFFFFF);
    SetBkMode(mem, TRANSPARENT);
    for (int i = 0; i < n; i++) {
        PatBlt(mem, 0, 0, cw, ch, BLACKNESS);
        TextOutW(mem, 0, 0, ramp + i, 1);
        long sum = 0;
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++) sum += GetGValue(GetPixel(mem, x, y));
        cov[i] = sum / (255.0 * cw * ch);
    }
    PatBlt(mem, 0, 0, cw, ch, BLACKNESS);
}

/* The image is cropped to fill the screen and shrunk to one pixel per cell. Brightness, stretched
   to the image's own range, picks the character. Colours are faithful: a cell is seen as the mix
   of glyph and background weighted by the glyph's coverage, so both are solved for that mix to
   equal the original pixel (glyph a lighter shade, background a darker one). */
static int convert(const double *cov, int n)
{
    void *img = NULL, *g = NULL;
    UINT iw, ih;
    if (!image[0] || GdipLoadImageFromFile(image, &img)) return 0;
    GdipGetImageWidth(img, &iw);
    GdipGetImageHeight(img, &ih);
    double sa = (double)(cols * cw) / (rows * ch), sx = 0, sy = 0, sw = iw, sh = ih;
    if ((double)iw / ih > sa) { sw = ih * sa; sx = (iw - sw) / 2; } else { sh = iw / sa; sy = (ih - sh) / 2; }

    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), cols, -rows, 1, 32 } };
    DWORD *px;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    SelectObject(dc, bmp);
    GdipCreateFromHDC(dc, &g);
    GdipSetInterpolationMode(g, 7);  /* high quality bicubic: averages properly when shrinking */
    GdipSetPixelOffsetMode(g, 4);
    GdipDrawImageRectRect(g, img, 0, 0, cols, rows, sx, sy, sw, sh, 2, NULL, NULL, NULL);
    GdipDeleteGraphics(g);
    GdipDisposeImage(img);
    GdiFlush();

    int total = cols * rows, hist[256] = { 0 }, lo = 0, hi = 255, acc = 0;
    for (int i = 0; i < total; i++) {
        DWORD p = px[i];
        hist[(299 * (p >> 16 & 255) + 587 * (p >> 8 & 255) + 114 * (p & 255)) / 1000]++;
    }
    for (int v = 0; v < 256; v++) {  /* ignore the darkest and brightest 2% */
        acc += hist[v];
        if (acc < total * 0.02) lo = v;
        if (acc < total * 0.98) hi = v;
    }
    double span = hi > lo ? hi - lo : 1;

    for (int i = 0; i < total; i++) {
        DWORD p = px[i];
        double r = p >> 16 & 255, gr = p >> 8 & 255, b = p & 255, max = fmax(r, fmax(gr, b));
        double v = ((299 * r + 587 * gr + 114 * b) / 1000 - lo) / span;
        int k = (int)(fmin(1, fmax(0, v)) * (n - 1) + 0.5);
        double c = cov[k];
        chars[i] = ramp[k];
        if (!glow) {  /* no background to balance with: brighten the glyph as far as it goes */
            double up = c > 0 && max > 0 ? fmin(1 / c, 255 / max) : 1;
            fg[i] = rgb(r * up, gr * up, b * up);
            continue;
        }
        /* glyph = colour * f, background = colour * q, with c*f + (1-c)*q = 1 */
        double f = c > 0 ? fmin((1 - 0.6 * (1 - c)) / c, 3) : 1;
        if (max > 0) f = fmin(f, 255 / max);
        double q = c < 1 ? fmax(0, (1 - c * f) / (1 - c)) : 0;
        fg[i] = rgb(r * f, gr * f, b * f);
        bg[i] = rgb(r * q, gr * q, b * q);
    }
    DeleteDC(dc);
    DeleteObject(bmp);
    return 1;
}

static void draw_cell(HDC dc, int i, WCHAR c)
{
    int x = i % cols * cw, y = i / cols * ch;
    if (glow) { SetBkMode(dc, OPAQUE); SetBkColor(dc, bg[i]); }
    else { PatBlt(dc, x, y, cw, ch, BLACKNESS); SetBkMode(dc, TRANSPARENT); }
    SetTextColor(dc, fg[i]);
    TextOutW(dc, x, y, &c, 1);
}

static void draw(void)
{
    /* Consolas glyphs are about 0.55 em wide: pick the size that gives the chosen column count. */
    int size = (int)(W / (double)COLUMNS[columns] / 0.55 + 0.5);
    font = CreateFontW(-size, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, FIXED_PITCH, L"Consolas");
    SelectObject(mem, font);
    SIZE cell;
    GetTextExtentPoint32W(mem, L"M", 1, &cell);
    cw = cell.cx > 0 ? cell.cx : 1;
    ch = cell.cy > 0 ? cell.cy : 1;
    cols = W / cw + 1;
    rows = H / ch + 1;
    chars = malloc(cols * rows * sizeof *chars);
    fg = malloc(cols * rows * sizeof *fg);
    bg = malloc(cols * rows * sizeof *bg);

    ramp = SETS[charset];
    int n = lstrlenW(ramp);
    double cov[128];
    coverage(cov, n);
    PatBlt(mem, 0, 0, W, H, BLACKNESS);
    if (convert(cov, n)) {
        for (int i = 0; i < cols * rows; i++)
            if (glow || chars[i] != ' ') draw_cell(mem, i, chars[i]);
    } else {
        static const WCHAR hint[] = L"Glyphscape: choose an image from the tray icon";
        free(chars);
        chars = NULL;
        SetTextColor(mem, 0xAAAAAA);
        TextOutW(mem, (W - COUNT(hint) * cw) / 2, H / 2, hint, COUNT(hint) - 1);
    }
}

/* ---- motion: moves strips of the finished image, edges filled with the last colour -------- */

static void shift_rows(HDC dst, HDC src, double amp)
{
    for (int y = 0; y < H; y += STRIP) {
        int dx = (int)lround(amp * sin(t * 1.3 + y * 0.012) + amp * 0.5 * sin(t * 0.7 + y * 0.031));
        BitBlt(dst, dx, y, W, STRIP, src, 0, y, SRCCOPY);
        if (dx > 0) StretchBlt(dst, 0, y, dx, STRIP, src, 0, y, 1, STRIP, SRCCOPY);
        else if (dx < 0) StretchBlt(dst, W + dx, y, -dx, STRIP, src, W - 1, y, 1, STRIP, SRCCOPY);
    }
}

static void shift_cols(HDC dst, HDC src, double amp)
{
    for (int x = 0; x < W; x += COL_STRIP) {  /* columns are slower to move: wider strips */
        int dy = (int)lround(amp * sin(t * 1.1 + x * 0.009) + amp * 0.5 * sin(t * 0.6 + x * 0.023));
        BitBlt(dst, x, dy, COL_STRIP, H, src, x, 0, SRCCOPY);
        if (dy > 0) StretchBlt(dst, x, 0, COL_STRIP, dy, src, x, 0, COL_STRIP, 1, SRCCOPY);
        else if (dy < 0) StretchBlt(dst, x, H + dy, COL_STRIP, -dy, src, x, H - 1, COL_STRIP, 1, SRCCOPY);
    }
}

/* Builds the next motion frame in `frame`; returns 0 when nothing changed. */
static int animate(void)
{
    double amp = fmax(3, W / 300.0);
    switch (motion) {
    case 1: shift_rows(frame, mem, amp); return 1;
    case 2: shift_cols(frame, mem, amp); return 1;
    case 3: shift_rows(mid, mem, amp * 0.8); shift_cols(frame, mid, amp * 0.8); return 1;
    case 4: {  /* breathe: slow zoom in and out around the centre */
        double zoom = 1 + 0.03 * (0.5 - 0.5 * cos(t * 0.5));
        int sw = (int)(W / zoom), sh = (int)(H / zoom);
        StretchBlt(frame, 0, 0, W, H, mem, (W - sw) / 2, (H - sh) / 2, sw, sh, SRCCOPY);
        return 1;
    }
    case 5:    /* glitch: now and then a few bands jump sideways for a moment */
        if (glitch_frames) {
            if (--glitch_frames) return 0;
            BitBlt(frame, 0, 0, W, H, mem, 0, 0, SRCCOPY);
            return 1;
        }
        if (rnd() % 25) return 0;
        BitBlt(frame, 0, 0, W, H, mem, 0, 0, SRCCOPY);
        for (int n = 1 + rnd() % 4; n > 0; n--) {
            int y = rnd() % H, h = 4 + rnd() % 40, dx = (rnd() & 1 ? -1 : 1) * (10 + (int)(rnd() % 60));
            BitBlt(frame, dx, y, W, h, mem, 0, y, SRCCOPY);
            if (dx > 0) StretchBlt(frame, 0, y, dx, h, mem, 0, y, 1, h, SRCCOPY);
            else StretchBlt(frame, W + dx, y, -dx, h, mem, W - 1, y, 1, h, SRCCOPY);
        }
        glitch_frames = 2 + rnd() % 3;
        return 1;
    }
    return 0;
}

/* ---- cursor effects: only the cells near the cursor and its trail are touched ------------- */

static struct { float x, y, born; } trail[MAX_TRAIL];
static int trail_n, *stamp, stamp_no, *last, last_n, *cur, cur_n, was_over;
static double last_x = -1e9, last_y = -1e9;

static HDC base(void) { return frame ? frame : mem; }  /* a cell without cursor effects */
static void restore(int i) { int x = i % cols * cw, y = i / cols * ch; BitBlt(back, x, y, cw, ch, base(), x, y, SRCCOPY); }
static void mark(int i) { stamp[i] = stamp_no; cur[cur_n++] = i; }
static void grow(RECT *r, int i)
{
    int x = i % cols * cw, y = i / cols * ch;
    if (x < r->left) r->left = x;
    if (y < r->top) r->top = y;
    if (x + cw > r->right) r->right = x + cw;
    if (y + ch > r->bottom) r->bottom = y + ch;
}

/* Wind: letters rustle like leaves, swapped for random characters or nudged aside. */
static int wind(int i, double k)
{
    if (rndf() > k) return 0;
    int x = i % cols * cw, y = i / cols * ch, n = lstrlenW(ramp);
    if (rnd() % 10 < 3)
        BitBlt(back, x, y, cw, ch, base(), x + (int)(rnd() % (cw + 1)) - cw / 2, y + (int)(rnd() % (ch / 2 + 1)) - ch / 4, SRCCOPY);
    else
        draw_cell(back, i, n > 1 ? ramp[1 + rnd() % (n - 1)] : ramp[0]);
    return 1;
}

/* Wake: like the water behind a boat, letters go soft and keep wobbling for a moment. */
static int wake(int i, double k)
{
    if (rndf() > k * 0.9) return 0;
    int x = i % cols * cw, y = i / cols * ch;
    BitBlt(back, x, y, cw, ch, blur, x + (int)(sin(t * 9 + i * 1.7) * k * cw * 0.7),
           y + (int)(cos(t * 7 + i * 0.9) * k * ch * 0.3), SRCCOPY);
    return 1;
}

/* Repel: characters near the cursor are pushed outward, like a lens. */
static void repel(int px, int py, RECT *dirty)
{
    int radius = cw * 5;
    for (int y = max(0, (py - radius) / ch); y <= min(rows - 1, (py + radius) / ch); y++)
        for (int x = max(0, (px - radius) / cw); x <= min(cols - 1, (px + radius) / cw); x++) {
            double dx = x * cw + cw / 2 - px, dy = y * ch + ch / 2 - py, d = sqrt(dx * dx + dy * dy);
            if (d >= radius || d < 1) continue;
            double push = (1 - d / radius) * radius * 0.45;
            BitBlt(back, x * cw, y * ch, cw, ch, base(), x * cw - (int)(dx / d * push), y * ch - (int)(dy / d * push), SRCCOPY);
            mark(y * cols + x);
            grow(dirty, y * cols + x);
        }
}

/* A blurred copy for Wake: shrink to a quarter and stretch back, smoothing both ways. */
static void build_blur(void)
{
    HBITMAP small_b;
    int sw = max(1, W / 4), sh = max(1, H / 4);
    HDC screen = GetDC(wall), small = CreateCompatibleDC(screen);
    small_b = CreateCompatibleBitmap(screen, sw, sh);
    ReleaseDC(wall, screen);
    SelectObject(small, small_b);
    blur = buffer(&blur_b);
    SetStretchBltMode(small, HALFTONE);
    SetStretchBltMode(blur, HALFTONE);
    StretchBlt(small, 0, 0, sw, sh, mem, 0, 0, W, H, SRCCOPY);
    StretchBlt(blur, 0, 0, W, H, small, 0, 0, sw, sh, SRCCOPY);
    DeleteDC(small);
    DeleteObject(small_b);
}

/* Updates the cursor layer in `back`. full: the motion already rebuilt the whole frame.
   Returns 1 and the area to repaint when any cell changed. */
static int cursor_step(int full, RECT *dirty)
{
    *dirty = (RECT){ INT_MAX, INT_MAX, INT_MIN, INT_MIN };
    if (!chars) return 0;

    POINT p;
    WCHAR cls[32];
    GetCursorPos(&p);
    GetClassNameW(WindowFromPoint(p), cls, COUNT(cls));
    int over = !lstrcmpW(cls, L"SysListView32") || !lstrcmpW(cls, L"SHELLDLL_DefView") || !lstrcmpW(cls, L"WorkerW")
            || !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"GlyphscapeWall");  /* bare desktop only */
    ScreenToClient(wall, &p);

    int moved = over && fabs(p.x - last_x) + fabs(p.y - last_y) >= cw;
    if (moved) {  /* fill the whole path since the last tick, one point per cell */
        double dx = p.x - last_x, dy = p.y - last_y, dist = sqrt(dx * dx + dy * dy);
        int steps = was_over && dist < W ? max(1, (int)(dist / cw)) : 1;
        for (int s = 1; s <= steps; s++) {
            if (trail_n == MAX_TRAIL) memmove(trail, trail + 1, --trail_n * sizeof *trail);
            trail[trail_n].x = last_x + dx * s / steps;
            trail[trail_n].y = last_y + dy * s / steps;
            trail[trail_n++].born = t;
        }
        last_x = p.x;
        last_y = p.y;
    }
    double life = mouse == 2 ? 0.9 : 0.5;
    int keep = 0;
    for (int i = 0; i < trail_n; i++) if (t - trail[i].born <= life) trail[keep++] = trail[i];
    trail_n = keep;

    /* Repel only changes with the cursor: nothing to do for a resting cursor on a still image. */
    if (mouse == 3 && !full && !moved && over == was_over) return 0;
    was_over = over;
    if (mouse == 2 && !blur && trail_n) build_blur();

    stamp_no++;
    cur_n = 0;
    if (mouse == 3) { if (over) repel(p.x, p.y, dirty); }
    else {
        int radius = mouse == 2 ? 3 : 2, ry = max(1, radius * cw / ch);
        for (int n = trail_n - 1; n >= 0; n--) {  /* newest first, so fresh points win */
            int cx = (int)(trail[n].x / cw), cy = (int)(trail[n].y / ch);
            double strength = 1 - (t - trail[n].born) / life;
            for (int y = max(0, cy - ry); y <= min(rows - 1, cy + ry); y++)
                for (int x = max(0, cx - radius); x <= min(cols - 1, cx + radius); x++) {
                    int i = y * cols + x;
                    if (stamp[i] == stamp_no) continue;
                    double dx = x - cx, dy = (y - cy) * (double)ch / cw, d = sqrt(dx * dx + dy * dy) / radius;
                    if (d > 1) continue;
                    double k = strength * (1 - d * 0.6);
                    if (mouse == 1 ? wind(i, k) : wake(i, k)) mark(i);
                    else if (!full) restore(i);
                    grow(dirty, i);
                }
        }
    }
    for (int j = 0; j < last_n; j++) {  /* cells touched last tick but not now go back to normal */
        if (stamp[last[j]] == stamp_no) continue;
        if (!full) restore(last[j]);
        grow(dirty, last[j]);
    }
    int *swap = last; last = cur; cur = swap;
    last_n = cur_n;
    return dirty->right > dirty->left;
}

/* ---- the wallpaper window --------------------------------------------------------------- */

/* True when a full-screen window (game, video, presentation) covers the monitor. */
static int desktop_hidden(void)
{
    HWND fg_w = GetForegroundWindow();
    WCHAR cls[16];
    if (!fg_w) return 0;
    GetClassNameW(fg_w, cls, COUNT(cls));
    if (!lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW")) return 0;
    RECT r;
    MONITORINFO mi = { sizeof mi };
    GetWindowRect(fg_w, &r);
    GetMonitorInfoW(MonitorFromWindow(fg_w, MONITOR_DEFAULTTONEAREST), &mi);
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
}

static void stop_motion(void)
{
    if (!back) return;
    KillTimer(wall, 1);
    free_buffer(&back, back_b);
    free_buffer(&frame, frame_b);
    free_buffer(&mid, mid_b);
    free_buffer(&blur, blur_b);
    free(stamp); free(last); free(cur);
    stamp = last = cur = NULL;
    trail_n = last_n = 0;
    present();
}

static void start_motion(void)
{
    stop_motion();
    if (!wall || (!motion && !mouse)) return;
    back = buffer(&back_b);
    SelectObject(back, font);
    BitBlt(back, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    if (motion) {
        frame = buffer(&frame_b);
        SetStretchBltMode(frame, COLORONCOLOR);
        BitBlt(frame, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    }
    if (motion == 3) mid = buffer(&mid_b);  /* wobble works in two passes */
    stamp = calloc(cols * rows, sizeof *stamp);
    last = malloc(cols * rows * sizeof *last);
    cur = malloc(cols * rows * sizeof *cur);
    SetTimer(wall, 1, mouse ? CURSOR_MS : FRAME_MS, NULL);
}

static void tick(void)
{
    if (desktop_hidden()) return;  /* nobody can see it: spend nothing */
    UINT ms = mouse ? CURSOR_MS : FRAME_MS;
    t += ms / 1000.0;
    int full = 0;
    if (motion && (motion_due += ms) >= FRAME_MS) {  /* motion keeps its own slower pace */
        motion_due = 0;
        if ((full = animate())) BitBlt(back, 0, 0, W, H, frame, 0, 0, SRCCOPY);
    }
    RECT r;
    int touched = mouse && cursor_step(full, &r);
    if (full) present();
    else if (touched) {
        HDC dc = GetDC(wall);
        BitBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, back, r.left, r.top, SRCCOPY);
        ReleaseDC(wall, dc);
    }
}

static LRESULT CALLBACK wall_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_TIMER: tick(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: ValidateRect(h, NULL); present(); return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

/* Asks Explorer to create the WorkerW layer between the wallpaper and the icons, then finds it. */
static HWND host_found;
static BOOL CALLBACK find_host(HWND h, LPARAM l)
{
    if (FindWindowExW(h, NULL, L"SHELLDLL_DefView", NULL)) host_found = FindWindowExW(NULL, h, L"WorkerW", NULL);
    return TRUE;
}
static HWND wallpaper_host(void)
{
    HWND progman = FindWindowW(L"Progman", NULL);
    SendMessageTimeoutW(progman, 0x052C, 0xD, 1, 0, 1000, NULL);
    SendMessageTimeoutW(progman, 0x052C, 0, 0, 0, 1000, NULL);
    if (FindWindowExW(progman, NULL, L"SHELLDLL_DefView", NULL))  /* Windows 11 24H2+ */
        return FindWindowExW(progman, NULL, L"WorkerW", NULL);
    host_found = NULL;
    EnumWindows(find_host, 0);
    return host_found;
}

static void detach(void)
{
    if (!wall) return;
    stop_motion();
    DestroyWindow(wall);
    wall = NULL;
    free_buffer(&mem, mem_b);
    DeleteObject(font);
    free(chars); free(fg); free(bg);
    chars = NULL;
    WCHAR path[MAX_PATH];  /* re-apply the user's wallpaper so nothing of ours is left */
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0);
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, path, 0);
}

/* (Re)creates the window and redraws; also after display changes and Explorer restarts. */
static void attach(void)
{
    detach();
    HWND host;
    if (!on || !(host = wallpaper_host())) return;
    RECT rc;
    GetClientRect(host, &rc);
    W = rc.right;
    H = rc.bottom;
    wall = CreateWindowExW(0, L"GlyphscapeWall", L"", WS_CHILD | WS_VISIBLE, 0, 0, W, H, host, NULL, inst, NULL);
    if (!wall) return;
    mem = buffer(&mem_b);
    draw();
    present();
    start_motion();
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);  /* drop decoder memory */
}

/* ---- tray ------------------------------------------------------------------------------- */

static void submenu(HMENU menu, const WCHAR *title, const WCHAR **names, int n, int base, int checked)
{
    HMENU sub = CreatePopupMenu();
    for (int i = 0; i < n; i++) AppendMenuW(sub, i == checked ? MF_CHECKED : 0, base + i, names[i]);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)sub, title);
}

static void choose_image(void)
{
    WCHAR path[MAX_PATH] = L"";
    OPENFILENAMEW ofn = { sizeof ofn };
    ofn.hwndOwner = tray;
    ofn.lpstrFilter = L"Images\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Choose an image for Glyphscape";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    lstrcpyW(image, path);
    RegSetKeyValueW(HKEY_CURRENT_USER, KEY, L"Image", REG_SZ, image, (lstrlenW(image) + 1) * sizeof(WCHAR));
    set_int(L"Wallpaper", on = 1);
    attach();
}

static void show_menu(void)
{
    WCHAR labels[COUNT(COLUMNS)][8];
    const WCHAR *cols_names[COUNT(COLUMNS)];
    int cols_checked = columns;
    for (int i = 0; i < COUNT(COLUMNS); i++) { wsprintfW(labels[i], L"%d", COLUMNS[i]); cols_names[i] = labels[i]; }

    HMENU m = CreatePopupMenu();
    AppendMenuW(m, on ? MF_CHECKED : 0, CMD_ON, L"ASCII wallpaper");
    AppendMenuW(m, 0, CMD_CHOOSE, L"Choose image...");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    submenu(m, L"Columns", cols_names, COUNT(COLUMNS), CMD_COLS, cols_checked);
    submenu(m, L"Characters", SET_NAMES, COUNT(SET_NAMES), CMD_SET, charset);
    AppendMenuW(m, glow ? MF_CHECKED : 0, CMD_GLOW, L"Glow behind characters");
    submenu(m, L"Motion", MOTIONS, COUNT(MOTIONS), CMD_MOTION, motion);
    submenu(m, L"Mouse", MOUSES, COUNT(MOUSES), CMD_MOUSE, mouse);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, 0, CMD_QUIT, L"Quit");

    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(tray);  /* so the menu closes when clicking elsewhere */
    int cmd = TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_RETURNCMD, p.x, p.y, 0, tray, NULL);
    DestroyMenu(m);

    if (cmd == CMD_QUIT) DestroyWindow(tray);
    else if (cmd == CMD_ON) { set_int(L"Wallpaper", on = !on); on ? attach() : detach(); }
    else if (cmd == CMD_CHOOSE) choose_image();
    else if (cmd == CMD_GLOW) { set_int(L"Glow", glow = !glow); attach(); }
    else if (cmd >= CMD_MOUSE) { set_int(L"Mouse", mouse = cmd - CMD_MOUSE); start_motion(); }
    else if (cmd >= CMD_MOTION) { set_int(L"Motion", motion = cmd - CMD_MOTION); start_motion(); }
    else if (cmd >= CMD_SET) { set_int(L"CharSet", charset = cmd - CMD_SET); attach(); }
    else if (cmd >= CMD_COLS) { set_int(L"ColumnsIndex", columns = cmd - CMD_COLS); attach(); }
}

static LRESULT CALLBACK tray_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_APP) {
        if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_LBUTTONUP) show_menu();
    } else if (msg == taskbar_created) {  /* Explorer restarted: our icon and window died with it */
        Shell_NotifyIconW(NIM_ADD, &nid);
        attach();
    } else if (msg == WM_DISPLAYCHANGE) attach();
    else if (msg == WM_DESTROY) PostQuitMessage(0);
    else return DefWindowProcW(h, msg, w, l);
    return 0;
}

/* The image to start with: the saved one, else the current Windows wallpaper (or the copy
   Windows keeps of it, in case the original file is gone). */
static void load_image(void)
{
    DWORD size = sizeof image;
    if (!RegGetValueW(HKEY_CURRENT_USER, KEY, L"Image", RRF_RT_REG_SZ, NULL, image, &size)) return;
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, image, 0);
    if (GetFileAttributesW(image) == INVALID_FILE_ATTRIBUTES)
        ExpandEnvironmentStringsW(L"%APPDATA%\\Microsoft\\Windows\\Themes\\TranscodedWallpaper", image, MAX_PATH);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmdline, int show)
{
    CreateMutexW(NULL, TRUE, L"Glyphscape.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    inst = hi;
    seed = GetTickCount() | 1;
    SetProcessDPIAware();  /* real pixels, so text stays sharp on scaled displays */

    ULONG_PTR token;
    GpInput gp = { 1 };
    GdiplusStartup(&token, &gp, NULL);

    on = get_int(L"Wallpaper", 1, 1);
    glow = get_int(L"Glow", 1, 1);
    columns = get_int(L"ColumnsIndex", 3, COUNT(COLUMNS) - 1);
    charset = get_int(L"CharSet", 0, COUNT(SETS) - 1);
    motion = get_int(L"Motion", 0, COUNT(MOTIONS) - 1);
    mouse = get_int(L"Mouse", 1, COUNT(MOUSES) - 1);
    load_image();

    WNDCLASSW wc = { 0, tray_proc, 0, 0, hi, NULL, NULL, NULL, NULL, L"GlyphscapeTray" };
    RegisterClassW(&wc);
    wc.lpfnWndProc = wall_proc;
    wc.lpszClassName = L"GlyphscapeWall";
    RegisterClassW(&wc);

    /* A hidden top-level window (not message-only, so it gets TaskbarCreated and display changes). */
    tray = CreateWindowExW(0, L"GlyphscapeTray", L"Glyphscape", 0, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    nid.cbSize = sizeof nid;
    nid.hWnd = tray;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP;
    nid.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    lstrcpyW(nid.szTip, L"Glyphscape");
    Shell_NotifyIconW(NIM_ADD, &nid);

    attach();
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    detach();
    return 0;
}
