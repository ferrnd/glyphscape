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
/* ...and to draw the app window's antialiased shapes. */
int WINAPI GdipSetSmoothingMode(void *graphics, int mode);
int WINAPI GdipCreateSolidFill(DWORD argb, void **brush);
int WINAPI GdipDeleteBrush(void *brush);
int WINAPI GdipCreatePen1(DWORD argb, float width, int unit, void **pen);
int WINAPI GdipSetPenDashStyle(void *pen, int style);
int WINAPI GdipDeletePen(void *pen);
int WINAPI GdipCreatePath(int fill_mode, void **path);
int WINAPI GdipAddPathArc(void *path, float x, float y, float w, float h, float start, float sweep);
int WINAPI GdipAddPathRectangle(void *path, float x, float y, float w, float h);
int WINAPI GdipClosePathFigure(void *path);
int WINAPI GdipDeletePath(void *path);
int WINAPI GdipFillPath(void *graphics, void *brush, void *path);
int WINAPI GdipDrawPath(void *graphics, void *pen, void *path);
int WINAPI GdipFillEllipse(void *graphics, void *brush, float x, float y, float w, float h);
int WINAPI GdipDrawLine(void *graphics, void *pen, float x1, float y1, float x2, float y2);
int WINAPI GdipSetClipRectI(void *graphics, int x, int y, int w, int h, int mode);
int WINAPI GdipResetClip(void *graphics);

/* ---- options ---------------------------------------------------------------------------- */

static const int COLUMNS[] = { 80, 120, 160, 200, 240, 320 };
static const WCHAR *SET_NAMES[] = { L"Classic", L"Binary", L"Blocks", L"Dense" };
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
enum { CMD_QUIT = 1, CMD_ON, CMD_OPEN };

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
static HWND tray, wall, main_w;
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
static HBITMAP shrink(const WCHAR *path, int w, int h, double aspect, HDC dc, DWORD **px)
{
    void *img = NULL, *g = NULL;
    UINT iw, ih;
    if (!path[0] || GdipLoadImageFromFile(path, &img)) return NULL;
    GdipGetImageWidth(img, &iw);
    GdipGetImageHeight(img, &ih);
    double sx = 0, sy = 0, sw = iw, sh = ih;
    if ((double)iw / ih > aspect) { sw = ih * aspect; sx = (iw - sw) / 2; } else { sh = iw / aspect; sy = (ih - sh) / 2; }
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, 32 } };
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)px, NULL, 0);
    HGDIOBJ old = SelectObject(dc, bmp);
    GdipCreateFromHDC(dc, &g);
    GdipSetInterpolationMode(g, 7);  /* high quality bicubic: averages properly when shrinking */
    GdipSetPixelOffsetMode(g, 4);
    GdipDrawImageRectRect(g, img, 0, 0, w, h, sx, sy, sw, sh, 2, NULL, NULL, NULL);
    GdipDeleteGraphics(g);
    GdipDisposeImage(img);
    GdiFlush();
    SelectObject(dc, old);
    return bmp;
}

static int convert(const double *cov, int n)
{
    DWORD *px;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = shrink(image, cols, rows, (double)(cols * cw) / (rows * ch), dc, &px);
    if (!bmp) { DeleteDC(dc); return 0; }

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
        static const WCHAR hint[] = L"Glyphscape: add an image in the Glyphscape window";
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

/* ---- library: copies of the user's images in %APPDATA%\Glyphscape\Library --------------- */

static WCHAR lib[MAX_PATH];
static int dpi = 96;
static const WCHAR RUN[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
typedef struct { WCHAR name[MAX_PATH]; HBITMAP thumb; } Item;
static Item *items;
static int item_n;

static int S(int v) { return MulDiv(v, dpi, 96); }
static void lib_path(WCHAR *out, const WCHAR *name) { wsprintfW(out, L"%s\\%s", lib, name); }
static void save_image(void) { RegSetKeyValueW(HKEY_CURRENT_USER, KEY, L"Image", REG_SZ, image, (lstrlenW(image) + 1) * sizeof(WCHAR)); }
static void refresh(void) { if (main_w) InvalidateRect(main_w, NULL, FALSE); }

/* Copies src into the library under its own name (numbered if taken); dst gets the copy.
   A file without an extension is the copy Windows keeps of its wallpaper: give it a real name. */
static int store(const WCHAR *src, WCHAR *dst)
{
    const WCHAR *name = wcsrchr(src, L'\\');
    name = name ? name + 1 : src;
    if (!wcschr(name, L'.')) name = L"Desktop wallpaper.jpg";
    lib_path(dst, name);
    for (int n = 2; !CopyFileW(src, dst, TRUE); n++) {
        if (GetLastError() != ERROR_FILE_EXISTS || n > 999) return 0;
        wsprintfW(dst, L"%s\\%d-%s", lib, n, name);
    }
    return 1;
}

static void use_image(const WCHAR *path)
{
    lstrcpyW(image, path);
    save_image();
    set_int(L"Wallpaper", on = 1);
    attach();
    refresh();
}

static HBITMAP thumbnail(const WCHAR *path, int w, int h)
{
    DWORD *px;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = shrink(path, w, h, (double)w / h, dc, &px);
    DeleteDC(dc);
    return bmp;
}

static void free_library(void)
{
    for (int i = 0; i < item_n; i++) DeleteObject(items[i].thumb);
    free(items);
    items = NULL;
    item_n = 0;
}

/* shortcut: thumbnails are decoded each time the window opens; cache them if libraries get big. */
static void load_library(void)
{
    WCHAR path[MAX_PATH];
    WIN32_FIND_DATAW fd;
    free_library();
    lib_path(path, L"*");
    HANDLE f = FindFirstFileW(path, &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        lib_path(path, fd.cFileName);
        HBITMAP bmp = thumbnail(path, S(164), S(100));
        if (!bmp) continue;  /* not an image */
        Item *grown = realloc(items, (item_n + 1) * sizeof *items);
        if (!grown) { DeleteObject(bmp); break; }
        items = grown;
        lstrcpyW(items[item_n].name, fd.cFileName);
        items[item_n++].thumb = bmp;
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}

static void add_files(const WCHAR *src)
{
    WCHAR dst[MAX_PATH];
    if (!store(src, dst)) { MessageBoxW(main_w, L"Could not copy the image into the library.", L"Glyphscape", MB_ICONERROR); return; }
    use_image(dst);
    load_library();
}

static void add_image(void)
{
    WCHAR src[MAX_PATH] = L"";
    OPENFILENAMEW ofn = { sizeof ofn };
    ofn.hwndOwner = main_w;
    ofn.lpstrFilter = L"Images\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff\0All files\0*.*\0";
    ofn.lpstrFile = src;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Add an image to Glyphscape";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) add_files(src);
}

static void remove_image(int i)
{
    WCHAR path[MAX_PATH];
    lib_path(path, items[i].name);
    if (MessageBoxW(main_w, L"Remove this wallpaper from your library?\nThe original image is not touched.",
                    L"Glyphscape", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    DeleteFileW(path);
    if (!lstrcmpiW(path, image)) { image[0] = 0; save_image(); attach(); }
    load_library();
}

static int autostart(void) { return !RegGetValueW(HKEY_CURRENT_USER, RUN, L"Glyphscape", RRF_RT_REG_SZ, NULL, NULL, NULL); }
static void set_autostart(int yes)
{
    WCHAR exe[MAX_PATH], cmd[MAX_PATH + 16];
    if (!yes) { RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"Glyphscape"); return; }
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wsprintfW(cmd, L"\"%s\" /tray", exe);
    RegSetKeyValueW(HKEY_CURRENT_USER, RUN, L"Glyphscape", REG_SZ, cmd, (lstrlenW(cmd) + 1) * sizeof(WCHAR));
}

/* ---- main window: drawn by hand, dark, one accent colour -------------------------------- */

/* Colours as 0xRRGGBB. */
enum { C_BG = 0x0D0F13, C_PANEL = 0x15181E, C_CARD = 0x1A1E26, C_CARD_HOVER = 0x232835, C_FIELD = 0x0F1217,
       C_HOVER = 0x262B37, C_BORDER = 0x2A303C, C_TEXT = 0xECEEF3, C_SOFT = 0xB8BDC9, C_DIM = 0x7C8394,
       C_ACCENT = 0x6EF0A0, C_ACCENT_HI = 0x9AF7BD, C_RED = 0xE5484D };

/* Everything clickable is registered while painting; the mouse is tested against that list. */
enum { Z_CLOSE = 1, Z_MIN, Z_ADD, Z_ON, Z_GLOW, Z_START, Z_CARD = 1000, Z_REMOVE = 2000, Z_SEG = 3000 };
enum { TITLE_H = 48, CARD_W = 176, CARD_H = 140, GAP = 16 };
typedef struct { RECT r; int id; } Zone;
static Zone zones[128];
static int zone_n, hover, pressed, tracking, scroll;
static RECT preview;
static HFONT f_body, f_small, f_label, f_head, f_brand, f_big;
static HICON logo;
static void *gg;  /* GDI+ graphics of the frame being painted, for antialiased shapes */

static COLORREF cr(DWORD c) { return RGB(c >> 16 & 255, c >> 8 & 255, c & 255); }
static int zone(RECT r, int id)
{
    if (zone_n < COUNT(zones)) zones[zone_n++] = (Zone){ r, id };
    return hover == id;
}
static int hit(int x, int y)
{
    POINT p = { x, y };
    for (int i = zone_n - 1; i >= 0; i--) if (PtInRect(&zones[i].r, p)) return zones[i].id;  /* topmost first */
    return 0;
}

static void round_path(void *p, RECT r, float rad)
{
    float x = r.left, y = r.top, w = r.right - r.left, h = r.bottom - r.top, d = 2 * rad;
    GdipAddPathArc(p, x, y, d, d, 180, 90);
    GdipAddPathArc(p, x + w - d, y, d, d, 270, 90);
    GdipAddPathArc(p, x + w - d, y + h - d, d, d, 0, 90);
    GdipAddPathArc(p, x, y + h - d, d, d, 90, 90);
    GdipClosePathFigure(p);
}
static void fill_path(void *p, DWORD c)
{
    void *b;
    GdipCreateSolidFill(0xFF000000 | c, &b);
    GdipFillPath(gg, b, p);
    GdipDeleteBrush(b);
    GdipDeletePath(p);
}
static void fill_round(RECT r, int rad, DWORD c) { void *p; GdipCreatePath(0, &p); round_path(p, r, rad); fill_path(p, c); }
static void stroke_round(RECT r, int rad, DWORD c, int width, int dashed)
{
    void *p, *pen;
    InflateRect(&r, -width / 2, -width / 2);
    GdipCreatePath(0, &p);
    round_path(p, r, rad);
    GdipCreatePen1(0xFF000000 | c, width, 2, &pen);
    if (dashed) GdipSetPenDashStyle(pen, 1);
    GdipDrawPath(gg, pen, p);
    GdipDeletePen(pen);
    GdipDeletePath(p);
}
/* Paints the corners outside a rounded rectangle, to round off a picture drawn there. */
static void round_corners(RECT r, int rad, DWORD c)
{
    void *p;
    GdipCreatePath(0, &p);
    GdipAddPathRectangle(p, r.left, r.top, r.right - r.left, r.bottom - r.top);
    round_path(p, r, rad);
    fill_path(p, c);
}
static void line(float x1, float y1, float x2, float y2, DWORD c)
{
    void *pen;
    GdipCreatePen1(0xFF000000 | c, S(10) / 8.0f, 2, &pen);
    GdipDrawLine(gg, pen, x1, y1, x2, y2);
    GdipDeletePen(pen);
}
static void text(HDC dc, const WCHAR *s, RECT r, HFONT f, DWORD c, UINT fmt)
{
    SelectObject(dc, f);
    SetTextColor(dc, cr(c));
    DrawTextW(dc, s, -1, &r, fmt | DT_NOPREFIX);
}
static RECT rect(int x, int y, int w, int h) { return (RECT){ x, y, x + w, y + h }; }

static void label(HDC dc, const WCHAR *s, int x, int y, int w)
{
    SetTextCharacterExtra(dc, S(1));
    text(dc, s, rect(x, y, w, S(16)), f_label, C_DIM, DT_SINGLELINE);
    SetTextCharacterExtra(dc, 0);
}

/* A row of buttons where one is chosen; returns the y below it. */
static int segmented(HDC dc, int x, int y, int w, int group, const WCHAR **names, int n, int per_row, int value)
{
    int pad = S(3), bh = S(30), rows_ = (n + per_row - 1) / per_row, bw = (w - 2 * pad - (per_row - 1) * pad) / per_row;
    RECT box = rect(x, y, w, 2 * pad + rows_ * bh + (rows_ - 1) * pad);
    fill_round(box, S(8), C_FIELD);
    for (int i = 0; i < n; i++) {
        RECT r = rect(x + pad + i % per_row * (bw + pad), y + pad + i / per_row * (bh + pad), bw, bh);
        int hov = zone(r, Z_SEG + group * 16 + i);
        if (i == value) fill_round(r, S(6), hov ? C_ACCENT_HI : C_ACCENT);
        else if (hov) fill_round(r, S(6), C_HOVER);
        text(dc, names[i], r, f_body, i == value ? C_BG : hov ? C_TEXT : C_SOFT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    return box.bottom;
}

/* A label with an on/off switch on the right; the whole row is clickable. */
static int toggle(HDC dc, int x, int y, int w, const WCHAR *title, const WCHAR *sub, int id, int value)
{
    RECT row = rect(x, y, w, S(40));
    int hov = zone(row, id);
    text(dc, title, rect(x, y + S(2), w - S(50), S(20)), f_body, C_TEXT, DT_SINGLELINE);
    text(dc, sub, rect(x, y + S(21), w - S(50), S(18)), f_small, C_DIM, DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT track = rect(x + w - S(40), y + S(9), S(40), S(22));
    fill_round(track, S(11), value ? (hov ? C_ACCENT_HI : C_ACCENT) : (hov ? C_HOVER : C_BORDER));
    void *b;
    GdipCreateSolidFill(0xFF000000 | (value ? C_BG : C_SOFT), &b);
    GdipFillEllipse(gg, b, value ? track.right - S(19) : track.left + S(3), track.top + S(3), S(16), S(16));
    GdipDeleteBrush(b);
    return row.bottom;
}

static void title_bar(HDC dc, int w)
{
    DrawIconEx(dc, S(20), (S(TITLE_H) - S(20)) / 2, logo, S(20), S(20), 0, NULL, DI_NORMAL);
    text(dc, L"glyphscape", rect(S(44), 0, S(140), S(TITLE_H)), f_brand, C_TEXT, DT_SINGLELINE | DT_VCENTER);
    RECT min_r = rect(w - S(92), 0, S(46), S(TITLE_H)), close_r = rect(w - S(46), 0, S(46), S(TITLE_H));
    if (zone(min_r, Z_MIN)) { void *p; GdipCreatePath(0, &p); GdipAddPathRectangle(p, min_r.left, 0, S(46), S(TITLE_H)); fill_path(p, C_HOVER); }
    if (zone(close_r, Z_CLOSE)) { void *p; GdipCreatePath(0, &p); GdipAddPathRectangle(p, close_r.left, 0, S(46), S(TITLE_H)); fill_path(p, C_RED); }
    float cx = min_r.left + S(23), cy = S(TITLE_H) / 2.0f, k = S(5);
    line(cx - k, cy, cx + k, cy, C_SOFT);
    cx = close_r.left + S(23);
    line(cx - k, cy - k, cx + k, cy + k, hover == Z_CLOSE ? 0xFFFFFF : C_SOFT);
    line(cx - k, cy + k, cx + k, cy - k, hover == Z_CLOSE ? 0xFFFFFF : C_SOFT);
}

static void empty_state(HDC dc, RECT v)
{
    int hov = zone(v, Z_ADD), cy = (v.top + v.bottom) / 2;
    fill_round(v, S(14), hov ? C_CARD : C_PANEL);
    stroke_round(v, S(14), hov ? C_ACCENT : C_BORDER, S(2), 1);
    text(dc, L"+", rect(v.left, cy - S(86), v.right - v.left, S(60)), f_big, C_ACCENT, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    text(dc, L"Add your first image", rect(v.left, cy - S(20), v.right - v.left, S(30)), f_head, C_TEXT, DT_CENTER | DT_SINGLELINE);
    text(dc, L"Drop pictures here, or click to browse", rect(v.left, cy + S(14), v.right - v.left, S(20)), f_body, C_SOFT, DT_CENTER | DT_SINGLELINE);
    text(dc, L"JPG  \x00B7  PNG  \x00B7  BMP  \x00B7  GIF", rect(v.left, cy + S(40), v.right - v.left, S(18)), f_small, C_DIM, DT_CENTER | DT_SINGLELINE);
}

static void gallery(HDC dc, RECT v)
{
    if (!item_n) { empty_state(dc, v); return; }
    int per = 3, rows_ = (item_n + per - 1) / per, vh = v.bottom - v.top;
    int content = rows_ * S(CARD_H) + (rows_ - 1) * S(GAP), max_scroll = max(0, content - vh);
    scroll = max(0, min(scroll, max_scroll));
    IntersectClipRect(dc, v.left, v.top, v.right, v.bottom);
    GdipSetClipRectI(gg, v.left, v.top, v.right - v.left, vh, 0);
    HDC t = CreateCompatibleDC(dc);
    for (int i = 0; i < item_n; i++) {
        int x = v.left + i % per * S(CARD_W + GAP), y = v.top + i / per * S(CARD_H + GAP) - scroll;
        RECT card = rect(x, y, S(CARD_W), S(CARD_H)), seen, thumb = rect(x + S(6), y + S(6), S(164), S(100));
        if (!IntersectRect(&seen, &card, &v)) continue;
        WCHAR path[MAX_PATH], name[MAX_PATH], *dot;
        lib_path(path, items[i].name);
        int active = on && !lstrcmpiW(path, image), hov = zone(seen, Z_CARD + i) || hover == Z_REMOVE + i;
        DWORD bg = hov ? C_CARD_HOVER : C_CARD;
        fill_round(card, S(12), bg);
        SelectObject(t, items[i].thumb);
        BitBlt(dc, thumb.left, thumb.top, S(164), S(100), t, 0, 0, SRCCOPY);
        round_corners(thumb, S(8), bg);
        if (active) {
            stroke_round(card, S(12), C_ACCENT, S(2), 0);
            RECT badge = rect(thumb.left + S(6), thumb.top + S(6), S(60), S(18));
            fill_round(badge, S(9), C_ACCENT);
            SetTextCharacterExtra(dc, S(1));
            text(dc, L"IN USE", badge, f_label, C_BG, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SetTextCharacterExtra(dc, 0);
        }
        lstrcpyW(name, items[i].name);
        if ((dot = wcsrchr(name, L'.'))) *dot = 0;
        text(dc, name, rect(x + S(10), thumb.bottom + S(4), S(CARD_W - 20), S(CARD_H - 110)), f_body,
             active ? C_TEXT : C_SOFT, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        if (hov) {  /* remove button in the corner of the picture */
            RECT xr = rect(thumb.right - S(28), thumb.top + S(6), S(22), S(22)), xs;
            if (IntersectRect(&xs, &xr, &v)) {
                int on_x = zone(xs, Z_REMOVE + i);
                void *b;
                GdipCreateSolidFill(on_x ? 0xFF000000 | C_RED : 0xCC0D0F13, &b);
                GdipFillEllipse(gg, b, xr.left, xr.top, S(22), S(22));
                GdipDeleteBrush(b);
                float cx = xr.left + S(11), cy = xr.top + S(11), k = S(4);
                line(cx - k, cy - k, cx + k, cy + k, 0xFFFFFF);
                line(cx - k, cy + k, cx + k, cy - k, 0xFFFFFF);
            }
        }
    }
    DeleteDC(t);
    SelectClipRgn(dc, NULL);
    GdipResetClip(gg);
    if (max_scroll) {  /* thin scroll indicator */
        int bar = max(S(30), vh * vh / content), top = v.top + (vh - bar) * scroll / max_scroll;
        fill_round(rect(v.right + S(6), top, S(4), bar), S(2), C_BORDER);
    }
}

static void draw_preview(HDC dc, RECT r)
{
    if (wall && W && H) {
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, NULL);
        StretchBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top,
                   back ? back : mem, 0, 0, W, H, SRCCOPY);
        round_corners(r, S(12), C_BG);
        RECT badge = rect(r.left + S(10), r.top + S(10), S(110), S(20));
        fill_round(badge, S(10), C_BG);
        SetTextCharacterExtra(dc, S(1));
        text(dc, L"LIVE PREVIEW", badge, f_label, C_ACCENT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextCharacterExtra(dc, 0);
    } else {
        fill_round(r, S(12), C_PANEL);
        text(dc, on ? L"Add an image to see it here" : L"The ASCII wallpaper is off", r, f_body, C_DIM,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

/* Repaints just the preview, straight to the window: the rest stays as it is. */
static void tick_preview(void)
{
    int pw = preview.right - preview.left, ph = preview.bottom - preview.top;
    HDC dc = GetDC(main_w), buf = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, pw, ph);
    SelectObject(buf, bmp);
    SetBkMode(buf, TRANSPARENT);
    GdipCreateFromHDC(buf, &gg);
    GdipSetSmoothingMode(gg, 4);
    GdipSetPixelOffsetMode(gg, 4);
    draw_preview(buf, rect(0, 0, pw, ph));
    GdipDeleteGraphics(gg);
    BitBlt(dc, preview.left, preview.top, pw, ph, buf, 0, 0, SRCCOPY);
    DeleteDC(buf);
    DeleteObject(bmp);
    ReleaseDC(main_w, dc);
}

static void paint(HDC dc, int w, int h)
{
    static const WCHAR *cols_names[] = { L"80", L"120", L"160", L"200", L"240", L"320" };
    WCHAR count[32];
    zone_n = 0;
    SetBkMode(dc, TRANSPARENT);
    GdipCreateFromHDC(dc, &gg);
    GdipSetSmoothingMode(gg, 4);
    GdipSetPixelOffsetMode(gg, 4);
    { void *p; GdipCreatePath(0, &p); GdipAddPathRectangle(p, 0, 0, w, h); fill_path(p, C_BG); }
    title_bar(dc, w);

    /* live preview: a scaled copy of what the wallpaper shows right now */
    int gx = S(24), gw = S(3 * CARD_W + 2 * GAP), ph = S(290);
    preview = rect(gx, S(58), gw, ph);
    if (wall && W && H) {
        int pw = min(gw, ph * W / H);
        preview = rect(gx + (gw - pw) / 2, S(58), pw, min(ph, pw * H / W));
    }
    draw_preview(dc, preview);

    /* library */
    int ly = preview.bottom + S(18);
    text(dc, L"Library", rect(gx, ly, S(200), S(30)), f_head, C_TEXT, DT_SINGLELINE);
    wsprintfW(count, item_n == 1 ? L"1 wallpaper" : L"%d wallpapers", item_n);
    text(dc, count, rect(gx, ly + S(30), S(200), S(18)), f_small, C_DIM, DT_SINGLELINE);
    if (item_n) {
        RECT add = rect(gx + gw - S(128), ly + S(6), S(128), S(36));
        fill_round(add, S(18), zone(add, Z_ADD) ? C_ACCENT_HI : C_ACCENT);
        text(dc, L"+  Add image", add, f_body, C_BG, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    gallery(dc, (RECT){ gx, ly + S(60), gx + gw, h - S(24) });

    /* settings */
    int px = gx + gw + S(20), pw = w - px - S(24), x = px + S(20), cw_ = pw - S(40), y;
    fill_round((RECT){ px, S(58), px + pw, h - S(24) }, S(14), C_PANEL);
    y = toggle(dc, x, S(74), cw_, L"ASCII wallpaper", L"Shown behind your desktop icons", Z_ON, on) + S(14);
    label(dc, L"COLUMNS", x, y, cw_);
    y = segmented(dc, x, y + S(20), cw_, 0, cols_names, COUNT(cols_names), 6, columns) + S(14);
    label(dc, L"CHARACTERS", x, y, cw_);
    y = segmented(dc, x, y + S(20), cw_, 1, SET_NAMES, COUNT(SET_NAMES), 4, charset) + S(10);
    y = toggle(dc, x, y, cw_, L"Glow", L"Light behind each character", Z_GLOW, glow) + S(10);
    label(dc, L"MOTION", x, y, cw_);
    y = segmented(dc, x, y + S(20), cw_, 2, MOTIONS, COUNT(MOTIONS), 3, motion) + S(14);
    label(dc, L"CURSOR EFFECT", x, y, cw_);
    y = segmented(dc, x, y + S(20), cw_, 3, MOUSES, COUNT(MOUSES), 4, mouse) + S(14);
    { void *p; GdipCreatePath(0, &p); GdipAddPathRectangle(p, x, y, cw_, 1); fill_path(p, C_BORDER); }
    toggle(dc, x, y + S(12), cw_, L"Start with Windows", L"Quietly, in the tray", Z_START, autostart());

    { void *p; GdipCreatePath(0, &p); GdipAddPathRectangle(p, 0, 0, w, h); GdipAddPathRectangle(p, 1, 1, w - 2, h - 2); fill_path(p, C_BORDER); }
    GdipDeleteGraphics(gg);
}

static void act(int id)
{
    HCURSOR old = SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_WAIT));  /* redrawing the wallpaper can take a moment */
    if (id == Z_CLOSE) { DestroyWindow(main_w); return; }
    if (id == Z_MIN) ShowWindow(main_w, SW_MINIMIZE);
    else if (id == Z_ADD) add_image();
    else if (id == Z_ON) { set_int(L"Wallpaper", on = !on); attach(); }
    else if (id == Z_GLOW) { set_int(L"Glow", glow = !glow); attach(); }
    else if (id == Z_START) set_autostart(!autostart());
    else if (id >= Z_SEG) {
        int group = (id - Z_SEG) / 16, v = (id - Z_SEG) % 16;
        if (group == 0) { set_int(L"ColumnsIndex", columns = v); attach(); }
        if (group == 1) { set_int(L"CharSet", charset = v); attach(); }
        if (group == 2) { set_int(L"Motion", motion = v); start_motion(); }
        if (group == 3) { set_int(L"Mouse", mouse = v); start_motion(); }
    } else if (id >= Z_REMOVE) remove_image(id - Z_REMOVE);
    else if (id >= Z_CARD) {
        WCHAR path[MAX_PATH];
        lib_path(path, items[id - Z_CARD].name);
        if (lstrcmpiW(path, image) || !on) use_image(path);
    }
    SetCursor(old);
    refresh();
}

static LRESULT CALLBACK main_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_CREATE: main_w = h; DragAcceptFiles(h, TRUE); SetTimer(h, 1, FRAME_MS, NULL); return 0;
    case WM_TIMER: if (back && wall && !IsIconic(h)) tick_preview(); return 0;  /* keep the preview moving */
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT rc;
        HDC dc = BeginPaint(h, &ps), buf = CreateCompatibleDC(dc);
        GetClientRect(h, &rc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        SelectObject(buf, bmp);
        paint(buf, rc.right, rc.bottom);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, buf, 0, 0, SRCCOPY);
        DeleteDC(buf);
        DeleteObject(bmp);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_NCHITTEST: {  /* our own title bar drags the window */
        POINT p = { (short)LOWORD(l), (short)HIWORD(l) };
        RECT rc;
        ScreenToClient(h, &p);
        GetClientRect(h, &rc);
        return p.y < S(TITLE_H) && p.x < rc.right - S(92) ? HTCAPTION : HTCLIENT;
    }
    case WM_MOUSEMOVE: {
        int id = hit((short)LOWORD(l), (short)HIWORD(l));
        if (!tracking) { TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h }; tracking = TrackMouseEvent(&tme); }
        if (id != hover) { hover = id; refresh(); }
        return 0;
    }
    case WM_MOUSELEAVE: tracking = 0; hover = 0; refresh(); return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) != HTCLIENT) break;
        SetCursor(LoadCursorW(NULL, hover ? (LPCWSTR)IDC_HAND : (LPCWSTR)IDC_ARROW));
        return TRUE;
    case WM_LBUTTONDOWN: pressed = hit((short)LOWORD(l), (short)HIWORD(l)); return 0;
    case WM_LBUTTONUP: {
        int id = hit((short)LOWORD(l), (short)HIWORD(l));
        if (id && id == pressed) act(id);
        pressed = 0;
        return 0;
    }
    case WM_MOUSEWHEEL: scroll -= GET_WHEEL_DELTA_WPARAM(w) * S(70) / WHEEL_DELTA; refresh(); return 0;
    case WM_KEYDOWN: if (w == VK_ESCAPE) DestroyWindow(h); return 0;
    case WM_DROPFILES: {
        WCHAR path[MAX_PATH];
        UINT n = DragQueryFileW((HDROP)w, 0xFFFFFFFF, NULL, 0);
        for (UINT i = 0; i < n; i++)
            if (DragQueryFileW((HDROP)w, i, path, MAX_PATH)) add_files(path);
        DragFinish((HDROP)w);
        refresh();
        return 0;
    }
    case WM_DESTROY: {
        HFONT fonts[] = { f_body, f_small, f_label, f_head, f_brand, f_big };
        for (int i = 0; i < COUNT(fonts); i++) DeleteObject(fonts[i]);
        DestroyIcon(logo);
        free_library();
        main_w = NULL;
        hover = tracking = 0;
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, w, l);
}

static HFONT ui_font(const WCHAR *face, int px, int weight)
{
    return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
}

static void open_window(void)
{
    if (!main_w) {
        HDC s = GetDC(NULL);
        dpi = GetDeviceCaps(s, LOGPIXELSX);
        ReleaseDC(NULL, s);
        f_body = ui_font(L"Segoe UI", 14, FW_NORMAL);
        f_small = ui_font(L"Segoe UI", 12, FW_NORMAL);
        f_label = ui_font(L"Segoe UI", 11, FW_SEMIBOLD);
        f_head = ui_font(L"Segoe UI", 22, FW_SEMIBOLD);
        f_brand = ui_font(L"Consolas", 17, FW_BOLD);
        f_big = ui_font(L"Segoe UI Light", 52, FW_LIGHT);
        logo = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, S(20), S(20), 0);
        load_library();
        RECT work;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        int w = S(900), h = S(700);
        CreateWindowExW(WS_EX_APPWINDOW, L"GlyphscapeMain", L"Glyphscape", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
                        (work.left + work.right - w) / 2, (work.top + work.bottom - h) / 2, w, h, NULL, NULL, inst, NULL);
        if (!main_w) return;
        ShowWindow(main_w, SW_SHOW);
    }
    ShowWindow(main_w, SW_RESTORE);
    SetForegroundWindow(main_w);
}

/* ---- tray ------------------------------------------------------------------------------- */

static void show_menu(void)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_DEFAULT, CMD_OPEN, L"Open Glyphscape");
    AppendMenuW(m, on ? MF_CHECKED : 0, CMD_ON, L"ASCII wallpaper");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, 0, CMD_QUIT, L"Quit");
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(tray);  /* so the menu closes when clicking elsewhere */
    int cmd = TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_RETURNCMD, p.x, p.y, 0, tray, NULL);
    DestroyMenu(m);
    if (cmd == CMD_QUIT) DestroyWindow(tray);
    else if (cmd == CMD_OPEN) open_window();
    else if (cmd == CMD_ON) {
        set_int(L"Wallpaper", on = !on);
        attach();
        refresh();
    }
}

static LRESULT CALLBACK tray_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_APP) {
        if (LOWORD(l) == WM_LBUTTONUP) open_window();
        else if (LOWORD(l) == WM_RBUTTONUP) show_menu();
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

/* The library folder; an image in use from outside it is copied in, so it shows up as saved. */
static void open_library(void)
{
    WCHAR copy[MAX_PATH];
    ExpandEnvironmentStringsW(L"%APPDATA%\\Glyphscape", lib, MAX_PATH);
    CreateDirectoryW(lib, NULL);
    lstrcatW(lib, L"\\Library");
    CreateDirectoryW(lib, NULL);
    int n = lstrlenW(lib);
    if (!image[0] || (lstrlenW(image) > n && CompareStringOrdinal(image, n, lib, n, TRUE) == CSTR_EQUAL)
        || GetFileAttributesW(image) == INVALID_FILE_ATTRIBUTES || !store(image, copy)) return;
    lstrcpyW(image, copy);
    save_image();
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmdline, int show)
{
    CreateMutexW(NULL, TRUE, L"Glyphscape.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {  /* already running: open its window instead */
        HWND running = FindWindowW(L"GlyphscapeTray", NULL);
        AllowSetForegroundWindow(ASFW_ANY);
        if (running && lstrcmpiW(cmdline, L"/tray")) PostMessageW(running, WM_APP, 0, WM_LBUTTONUP);
        return 0;
    }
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
    open_library();

    WNDCLASSW wc = { 0, tray_proc, 0, 0, hi, NULL, NULL, NULL, NULL, L"GlyphscapeTray" };
    RegisterClassW(&wc);
    wc.lpfnWndProc = wall_proc;
    wc.lpszClassName = L"GlyphscapeWall";
    RegisterClassW(&wc);
    wc.lpfnWndProc = main_proc;
    wc.lpszClassName = L"GlyphscapeMain";
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.style = CS_DROPSHADOW;
    RegisterClassW(&wc);

    /* A hidden top-level window (not message-only, so it gets TaskbarCreated and display changes). */
    tray = CreateWindowExW(0, L"GlyphscapeTray", L"Glyphscape", 0, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    nid.cbSize = sizeof nid;
    nid.hWnd = tray;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP;
    nid.hIcon = LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    lstrcpyW(nid.szTip, L"Glyphscape");
    Shell_NotifyIconW(NIM_ADD, &nid);

    attach();
    if (lstrcmpiW(cmdline, L"/tray")) open_window();  /* started with Windows: stay in the tray */
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
        { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (main_w) DestroyWindow(main_w);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    detach();
    return 0;
}
