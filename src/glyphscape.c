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
int WINAPI GdipDeleteBrush(void *brush);
int WINAPI GdipCreatePen1(DWORD argb, float width, int unit, void **pen);
int WINAPI GdipDeletePen(void *pen);
int WINAPI GdipCreatePath(int fill_mode, void **path);
int WINAPI GdipAddPathArc(void *path, float x, float y, float w, float h, float start, float sweep);
int WINAPI GdipClosePathFigure(void *path);
int WINAPI GdipDeletePath(void *path);
int WINAPI GdipFillPath(void *graphics, void *brush, void *path);
int WINAPI GdipDrawPath(void *graphics, void *pen, void *path);
int WINAPI GdipAddPathEllipse(void *path, float x, float y, float w, float h);
int WINAPI GdipAddPathLine(void *path, float x1, float y1, float x2, float y2);
int WINAPI GdipAddPathPolygon(void *path, const void *points, int n);
int WINAPI GdipCreateLineBrushI(const POINT *a, const POINT *b, DWORD c1, DWORD c2, int wrap, void **brush);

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

static int preview_point(POINT *p);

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
    if (!lstrcmpW(cls, L"GlyphscapeMain") && preview_point(&p)) over = 1;  /* the app's preview stands in for the desktop */
    else ScreenToClient(wall, &p);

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
        HBITMAP bmp = thumbnail(path, S(112), S(70));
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

/* ---- main window: the Windows XP (Luna) look in black, as in ASCII Video Studio ---------- */

/* Colours as 0xRRGGBB, the same palette as ASCII Video Studio. */
enum { FACE = 0x181818, EDGE = 0x3A3A3A, GROUP_EDGE = 0x464646, LEGEND = 0x78AAFF, FIELD_EDGE = 0x5A5A5A,
       CONTROL_EDGE = 0x8C8C8C, SELECT = 0x316AC5, HOT = 0xF8B330, FORE = 0xE8E8E8, FIELD = 0x0A0A0A,
       FRAME = 0x121212, FRAME_INACTIVE = 0x3C3C3C, DISABLED = 0x646464, GREEN = 0x33FF33, DIM_GREEN = 0x1C9C1C,
       LINE_GREEN = 0x0A3A0A };

/* Everything clickable is registered while painting; the mouse is tested against that list. */
enum { Z_CLOSE = 1, Z_MIN, Z_MAX, Z_ADD, Z_REMOVE, Z_ON, Z_GLOW, Z_START, Z_SLIDER, Z_CARD = 1000, Z_RADIO = 3000 };
enum { BORDER = 4, TITLE_H = 30, STATUS_H = 22, BAR = 17, CELL_W = 128, CELL_H = 100, WIN_W = 880, WIN_H = 580,
       MIN_W = 660, MIN_H = 545, SIDE_W = 290 };
typedef struct { RECT r; int id; } Zone;
typedef struct { float x, y; } PointF;
static Zone zones[128];
static int zone_n, hover, pressed, tracking, scroll, active = 1, caret, ticks, dragging, slide_start, zoomed;
static RECT term, slider_r, shown, restore_r;  /* the terminal with the live preview, the columns slider, the picture in it */
static HFONT f_ui, f_small, f_title, f_mono;
static HICON logo;
static HDC pdc;                   /* the buffer being painted */
static void *gg;                  /* GDI+ on that buffer, for antialiased shapes */

static COLORREF cr(DWORD c) { return RGB(c >> 16 & 255, c >> 8 & 255, c & 255); }
static RECT rect(int x, int y, int w, int h) { return (RECT){ x, y, x + w, y + h }; }
static DWORD mix(DWORD a, DWORD b, double t)
{
    DWORD m = 0;
    for (int s = 0; s <= 16; s += 8) m |= (DWORD)(int)((a >> s & 255) + ((int)(b >> s & 255) - (int)(a >> s & 255)) * t) << s;
    return m;
}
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

/* GDI: flat fills, lines and text. */
static void fill(RECT r, DWORD c) { HBRUSH b = CreateSolidBrush(cr(c)); FillRect(pdc, &r, b); DeleteObject(b); }
static void outline(RECT r, DWORD c) { HBRUSH b = CreateSolidBrush(cr(c)); FrameRect(pdc, &r, b); DeleteObject(b); }
static void hline(int x1, int x2, int y, DWORD c) { fill((RECT){ x1, y, x2, y + 1 }, c); }
static void vline(int x, int y1, int y2, DWORD c) { fill((RECT){ x, y1, x + 1, y2 }, c); }
static void text(const WCHAR *s, RECT r, HFONT f, DWORD c, UINT fmt)
{
    SelectObject(pdc, f);
    SetTextColor(pdc, cr(c));
    DrawTextW(pdc, s, -1, &r, fmt | DT_NOPREFIX);
}
static int text_w(const WCHAR *s, HFONT f) { SIZE z; SelectObject(pdc, f); GetTextExtentPoint32W(pdc, s, lstrlenW(s), &z); return z.cx; }
/* A vertical gradient through several colours, one row at a time. */
static void vgrad(RECT r, const DWORD *c, const float *stop, int n)
{
    int h = r.bottom - r.top;
    for (int y = 0; y < h; y++) {
        float k = h > 1 ? (float)y / (h - 1) : 0;
        int i = 0;
        while (i < n - 2 && k > stop[i + 1]) i++;
        double t = (k - stop[i]) / (stop[i + 1] - stop[i]);
        hline(r.left, r.right, r.top + y, mix(c[i], c[i + 1], t < 0 ? 0 : t > 1 ? 1 : t));
    }
}

/* GDI+: antialiased shapes. Each helper consumes the path it is given. */
static void *new_path(void) { void *p; GdipCreatePath(0, &p); return p; }
static void *round_path(RECT r, float rad)
{
    void *p = new_path();
    float x = r.left, y = r.top, w = r.right - r.left, h = r.bottom - r.top, d = 2 * rad;
    GdipAddPathArc(p, x, y, d, d, 180, 90);
    GdipAddPathArc(p, x + w - d, y, d, d, 270, 90);
    GdipAddPathArc(p, x + w - d, y + h - d, d, d, 0, 90);
    GdipAddPathArc(p, x, y + h - d, d, d, 90, 90);
    GdipClosePathFigure(p);
    return p;
}
static void *ellipse(RECT r) { void *p = new_path(); GdipAddPathEllipse(p, r.left, r.top, r.right - r.left, r.bottom - r.top); return p; }
/* Gradient from the top-left corner of r to its bottom (diagonal: bottom-right). */
static void grad_path(void *p, RECT r, DWORD top, DWORD bottom, int diagonal)
{
    POINT a = { r.left, r.top - 1 }, b = { diagonal ? r.right : r.left, r.bottom + 1 };
    void *br;
    GdipCreateLineBrushI(&a, &b, 0xFF000000 | top, 0xFF000000 | bottom, 0, &br);
    GdipFillPath(gg, br, p);
    GdipDeleteBrush(br);
    GdipDeletePath(p);
}
static void stroke_path(void *p, DWORD c, float width)
{
    void *pen;
    GdipCreatePen1(0xFF000000 | c, width, 2, &pen);
    GdipDrawPath(gg, pen, p);
    GdipDeletePen(pen);
    GdipDeletePath(p);
}
static void stroke_lines(const PointF *pts, int n, DWORD c, float width)
{
    void *p = new_path();
    for (int i = 0; i + 1 < n; i++) GdipAddPathLine(p, pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y);
    stroke_path(p, c, width);
}

/* ---- controls --------------------------------------------------------------------------- */

static void group(RECT r, const WCHAR *caption)
{
    int w = text_w(caption, f_ui);
    stroke_path(round_path(rect(r.left, r.top + S(6), r.right - r.left - 1, r.bottom - r.top - S(7)), S(3)), GROUP_EDGE, 1);
    fill(rect(r.left + S(6), r.top, w + S(2), S(14)), FACE);
    text(caption, rect(r.left + S(7), r.top, w + S(2), S(14)), f_ui, LEGEND, DT_SINGLELINE);
}

static void button(RECT r, const WCHAR *label, int id, int enabled)
{
    int hov = enabled && zone(r, id), down = hov && pressed == id;
    grad_path(round_path(r, S(3)), r, down ? 0x1E1E1E : 0x505050, down ? 0x333333 : 0x262626, 0);
    if (hov && !down) {  /* the orange hot-track bevel */
        RECT b = r;
        InflateRect(&b, -1, -1);
        hline(b.left + 1, b.right - 1, b.top, 0xFFF0CF);
        vline(b.left, b.top + 1, b.bottom - 1, 0xF9B33C);
        vline(b.right - 1, b.top + 1, b.bottom - 1, 0xF9B33C);
        hline(b.left + 1, b.right - 1, b.top + 1, 0xF9B33C);
        hline(b.left + 1, b.right - 1, b.bottom - 1, 0xE59700);
        hline(b.left + 1, b.right - 1, b.bottom - 2, 0xE59700);
    }
    stroke_path(round_path(rect(r.left, r.top, r.right - r.left - 1, r.bottom - r.top - 1), S(3)), enabled ? 0 : 0x3A3A3A, 1);
    text(label, r, f_ui, enabled ? FORE : DISABLED, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

/* A check box, or a radio button. */
static void check(int x, int y, int w, const WCHAR *label, int id, int on_, int radio)
{
    RECT row = rect(x, y, w, S(17)), box = rect(x, y + S(2), S(12), S(12));
    int hov = zone(row, id), down = hov && pressed == id;
    float bx = box.left, by = box.top, u = S(12) / 12.0f;
    grad_path(radio ? ellipse(box) : round_path(box, 0.01f), box, down ? 0x111111 : 0x1A1A1A, down ? 0x202020 : 0x3A3A3A, 1);
    if (hov) stroke_path(radio ? ellipse(rect(box.left + S(2), box.top + S(2), S(8), S(8)))
                               : round_path(rect(box.left + S(2), box.top + S(2), S(8), S(8)), 0.01f), HOT, 2 * u);
    stroke_path(radio ? ellipse(box) : round_path(box, 0.01f), CONTROL_EDGE, u);
    if (on_ && radio) grad_path(ellipse(rect(box.left + S(3), box.top + S(3), S(6), S(6))), rect(box.left + S(3), box.top + S(3), S(6), S(6)), 0x55D551, 0x098E09, 1);
    if (on_ && !radio) {
        PointF tick[] = { { bx + 3 * u, by + 6 * u }, { bx + 5 * u, by + 8 * u }, { bx + 9 * u, by + 3 * u } };
        stroke_lines(tick, 3, 0x21A121, 2 * u);
    }
    text(label, rect(x + S(17), y, w - S(17), S(17)), f_ui, FORE, DT_VCENTER | DT_SINGLELINE);
}

static int slider_x(int v) { return slider_r.left + S(5) + v * (slider_r.right - slider_r.left - S(11)) / (COUNT(COLUMNS) - 1); }

/* The XP trackbar: a sunken track, ticks, and a thumb pointing down. */
static void slider(RECT r)
{
    slider_r = r;
    int hov = zone(r, Z_SLIDER) || dragging, cy = (r.top + r.bottom) / 2;
    RECT t = rect(r.left + S(2), cy - S(2), r.right - r.left - S(5), S(3));
    fill(t, FIELD);
    hline(t.left, t.right, t.top, 0);
    vline(t.left, t.top, t.bottom, 0);
    hline(t.left, t.right + 1, t.bottom, 0x4A4A4A);
    vline(t.right, t.top, t.bottom, 0x4A4A4A);
    for (int i = 0; i < COUNT(COLUMNS); i++) vline(slider_x(i), cy + S(10), cy + S(13), FIELD_EDGE);
    float x = slider_x(columns), top = cy - S(9), u = S(10) / 10.0f;
    PointF pts[] = { { x - 5 * u, top }, { x + 5 * u, top }, { x + 5 * u, top + 13 * u }, { x, top + 18 * u }, { x - 5 * u, top + 13 * u } };
    void *p = new_path();
    GdipAddPathPolygon(p, pts, 5);
    grad_path(p, rect(x - 5 * u, top, 11 * u, 19 * u), 0x6A6A6A, 0x383838, 0);
    PointF accent[] = { { x - 4 * u, top + 13 * u }, { x, top + 17 * u }, { x + 4 * u, top + 13 * u } };
    stroke_lines(accent, 3, hov ? 0xFAC360 : 0x21A121, 2 * u);
    p = new_path();
    GdipAddPathPolygon(p, pts, 5);
    stroke_path(p, 0x0A0A0A, u);
}

static void caption_button(RECT r, int id)
{
    int hov = zone(r, id), down = hov && pressed == id;
    DWORD top = id == Z_CLOSE ? 0xE5795E : 0x5A5A5A, bottom = id == Z_CLOSE ? 0xC23A1A : 0x1E1E1E, swap;
    if (!active) { top = 0x4A4A4A; bottom = 0x333333; }
    if (down) { swap = top; top = bottom; bottom = swap; }
    else if (hov) { top = mix(top, 0xFFFFFF, .25); bottom = mix(bottom, 0xFFFFFF, .25); }
    grad_path(round_path(r, S(3)), r, top, bottom, 1);
    stroke_path(round_path(rect(r.left, r.top, r.right - r.left - 1, r.bottom - r.top - 1), S(3)), 0xFFFFFF, 1);
    if (id == Z_MIN) { fill(rect(r.left + S(5), r.bottom - S(7), S(7), S(3)), 0xFFFFFF); return; }
    if (id == Z_MAX) {
        if (zoomed) {  /* restore: two overlapping windows */
            outline(rect(r.left + S(8), r.top + S(4), S(9), S(8)), 0xFFFFFF);
            fill(rect(r.left + S(8), r.top + S(4), S(9), S(2)), 0xFFFFFF);
            fill(rect(r.left + S(5), r.top + S(8), S(9), S(8)), bottom);
            outline(rect(r.left + S(5), r.top + S(8), S(9), S(8)), 0xFFFFFF);
            fill(rect(r.left + S(5), r.top + S(8), S(9), S(2)), 0xFFFFFF);
        } else {
            outline(rect(r.left + S(5), r.top + S(5), S(11), S(11)), 0xFFFFFF);
            fill(rect(r.left + S(5), r.top + S(5), S(11), S(3)), 0xFFFFFF);
        }
        return;
    }
    float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f, k = S(4);
    PointF a[] = { { cx - k, cy - k }, { cx + k, cy + k } }, b[] = { { cx + k, cy - k }, { cx - k, cy + k } };
    stroke_lines(a, 2, 0xFFFFFF, S(2));
    stroke_lines(b, 2, 0xFFFFFF, S(2));
}

static void title_bar(int w)
{
    static const DWORD lit[] = { 0x6A6A6A, 0x3A3A3A, 0x1A1A1A, 0x0A0A0A, 0x000000 }, dim[] = { 0x5A5A5A, 0x444444, 0x383838, 0x333333, 0x2A2A2A };
    static const float stops[] = { 0, .1f, .45f, .88f, 1 };
    vgrad(rect(0, 0, w, S(TITLE_H)), active ? lit : dim, stops, 5);
    DrawIconEx(pdc, S(7), (S(TITLE_H) - S(16)) / 2, logo, S(16), S(16), 0, NULL, DI_NORMAL);
    RECT r = rect(S(28), 0, w - S(110), S(TITLE_H)), shadow = rect(S(29), 1, w - S(110), S(TITLE_H));
    if (active) text(L"Glyphscape", shadow, f_title, 0, DT_VCENTER | DT_SINGLELINE);
    text(L"Glyphscape", r, f_title, active ? 0xFFFFFF : 0x9A9A9A, DT_VCENTER | DT_SINGLELINE);
    caption_button(rect(w - S(5) - S(69) + S(2), S(5), S(21), S(21)), Z_MIN);
    caption_button(rect(w - S(5) - S(46) + S(2), S(5), S(21), S(21)), Z_MAX);
    caption_button(rect(w - S(5) - S(23) + S(2), S(5), S(21), S(21)), Z_CLOSE);
}

/* ---- panels ----------------------------------------------------------------------------- */

static void lower(WCHAR *dst, const WCHAR *src) { lstrcpyW(dst, src); CharLowerW(dst); }

/* A black terminal: a command line on top, the wallpaper as it is right now, a status line below. */
static void terminal(RECT t)
{
    WCHAR line[MAX_PATH + 160], chars_[16], motion_[16], cursor_[16], size[32] = L"";
    const WCHAR *name = wcsrchr(image, L'\\');
    fill(t, 0);
    hline(t.left, t.right, t.top, 0x808080);
    vline(t.left, t.top, t.bottom, 0x808080);
    hline(t.left, t.right, t.bottom - 1, 0xFFFFFF);
    vline(t.right - 1, t.top, t.bottom, 0xFFFFFF);
    RECT in = { t.left + 2, t.top + 2, t.right - 2, t.bottom - 2 };
    RECT top = rect(in.left + S(5), in.top, in.right - in.left - S(10), S(BAR)), bottom = rect(in.left + S(5), in.bottom - S(BAR), in.right - in.left - S(10), S(BAR));
    lower(chars_, SET_NAMES[charset]);
    lower(motion_, MOTIONS[motion]);
    lower(cursor_, MOUSES[mouse]);
    if (image[0])
        wsprintfW(line, L"C:\\> glyphscape \"%s\" --cols %d --chars %s --motion %s --cursor %s%s%s", name ? name + 1 : image,
                  COLUMNS[columns], chars_, motion_, cursor_, glow ? L" --glow" : L"", caret ? L"_" : L" ");
    else wsprintfW(line, L"C:\\> glyphscape%s", caret ? L"_" : L" ");
    text(line, top, f_mono, GREEN, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    text(!wall ? L"[ OFF ]" : motion || mouse ? L"[ LIVE ]" : L"[ STILL ]", bottom, f_mono, DIM_GREEN, DT_VCENTER | DT_SINGLELINE);
    if (wall && chars) wsprintfW(size, L"%dx%d cells", cols, rows);
    text(size, bottom, f_mono, DIM_GREEN, DT_VCENTER | DT_SINGLELINE | DT_RIGHT);
    hline(in.left, in.right, in.top + S(BAR), LINE_GREEN);
    hline(in.left, in.right, in.bottom - S(BAR) - 1, LINE_GREEN);

    RECT screen = { in.left + S(4), in.top + S(BAR) + S(4), in.right - S(4), in.bottom - S(BAR) - S(5) };
    int sw = screen.right - screen.left, sh = screen.bottom - screen.top;
    shown = (RECT){ 0 };
    if (!wall || !W || !H) {
        text(on ? L"Nothing to show yet.\n\nDrop a picture on this window, or use Add image..."
                : L"The ASCII wallpaper is off.\n\nTick Show ASCII wallpaper to bring it back.",
             rect(screen.left, screen.top + sh / 2 - S(24), sw, S(60)), f_mono, GREEN, DT_CENTER | DT_WORDBREAK);
        return;
    }
    int w = min(sw, sh * W / H), h = min(sh, w * H / W);
    shown = rect(screen.left + (sw - w) / 2 - t.left, screen.top + (sh - h) / 2 - t.top, w, h);  /* relative to the terminal */
    SetStretchBltMode(pdc, HALFTONE);
    SetBrushOrgEx(pdc, 0, 0, NULL);
    StretchBlt(pdc, screen.left + (sw - w) / 2, screen.top + (sh - h) / 2, w, h, back ? back : mem, 0, 0, W, H, SRCCOPY);
}

/* The library, like an Explorer icon view: thumbnails with names, blue selection. */
static int in_use(void)
{
    WCHAR path[MAX_PATH];
    for (int i = 0; i < item_n; i++) { lib_path(path, items[i].name); if (!lstrcmpiW(path, image)) return i; }
    return -1;
}

static void library(RECT f)
{
    fill(f, FIELD);
    outline(f, FIELD_EDGE);
    RECT v = { f.left + S(4), f.top + S(4), f.right - S(8), f.bottom - S(4) };
    if (!item_n) {
        zone(f, Z_ADD);
        text(L"Your library is empty.\nDrop pictures here, or click Add image...", rect(f.left, (f.top + f.bottom) / 2 - S(14), f.right - f.left, S(30)),
             f_ui, 0x9A9A9A, DT_CENTER | DT_WORDBREAK);
        return;
    }
    int per = max(1, (v.right - v.left) / S(CELL_W)), rows_ = (item_n + per - 1) / per, vh = v.bottom - v.top;
    int content = rows_ * S(CELL_H), max_scroll = max(0, content - vh), cur = in_use();
    scroll = max(0, min(scroll, max_scroll));
    IntersectClipRect(pdc, v.left, v.top, v.right, v.bottom);
    HDC t = CreateCompatibleDC(pdc);
    for (int i = 0; i < item_n; i++) {
        RECT cell = rect(v.left + i % per * S(CELL_W), v.top + i / per * S(CELL_H) - scroll, S(CELL_W), S(CELL_H)), seen;
        if (!IntersectRect(&seen, &cell, &v)) continue;
        int hov = zone(seen, Z_CARD + i), sel = i == cur;
        RECT th = rect(cell.left + (S(CELL_W) - S(112)) / 2, cell.top + S(4), S(112), S(70));
        SelectObject(t, items[i].thumb);
        BitBlt(pdc, th.left, th.top, S(112), S(70), t, 0, 0, SRCCOPY);
        RECT b = th;
        InflateRect(&b, 1, 1);
        outline(b, sel ? SELECT : hov ? HOT : 0x808080);
        if (sel) { InflateRect(&b, 1, 1); outline(b, SELECT); }
        WCHAR name[MAX_PATH], *dot;
        lstrcpyW(name, items[i].name);
        if ((dot = wcsrchr(name, L'.'))) *dot = 0;
        int lw = min(text_w(name, f_ui) + S(4), S(CELL_W) - S(8));
        RECT label = rect(cell.left + (S(CELL_W) - lw) / 2, th.bottom + S(5), lw, S(14));
        if (sel) fill(label, SELECT);
        text(name, label, f_ui, sel ? 0xFFFFFF : FORE, DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    DeleteDC(t);
    SelectClipRgn(pdc, NULL);
    if (max_scroll) {
        int bar = max(S(20), vh * vh / content), top = v.top + (vh - bar) * scroll / max_scroll;
        fill(rect(f.right - S(6), top, S(3), bar), FIELD_EDGE);
    }
}

static void status_bar(RECT r)
{
    WCHAR fields[3][32];
    fill(r, FACE);
    hline(r.left, r.right, r.top, EDGE);
    wsprintfW(fields[0], item_n == 1 ? L"1 wallpaper" : L"%d wallpapers", item_n);
    wsprintfW(fields[1], L"%d columns", COLUMNS[columns]);
    lstrcpyW(fields[2], MOTIONS[motion]);
    int x = r.right - S(3);
    for (int i = 2; i >= 0; i--) {
        int w = text_w(fields[i], f_ui) + S(12);
        x -= w + S(2);
        RECT f = rect(x, r.top + S(3), w, r.bottom - r.top - S(5));
        outline(f, 0x3C3C3C);
        text(fields[i], rect(f.left + S(4), f.top, w - S(6), f.bottom - f.top), f_ui, FORE, DT_VCENTER | DT_SINGLELINE);
    }
    RECT main_f = rect(r.left + S(2), r.top + S(3), x - r.left - S(4), r.bottom - r.top - S(5));
    outline(main_f, 0x3C3C3C);
    text(!on ? L"Wallpaper off" : wall ? L"Ready" : L"Waiting for the desktop", rect(main_f.left + S(4), main_f.top, main_f.right - main_f.left - S(6), main_f.bottom - main_f.top),
         f_ui, FORE, DT_VCENTER | DT_SINGLELINE);
}

/* Radio buttons in a grid, two per row. */
static void radios(int x, int y, int w, int group_, const WCHAR **names, int n, int value)
{
    for (int i = 0; i < n; i++) check(x + i % 2 * (w / 2), y + i / 2 * S(22), w / 2, names[i], Z_RADIO + group_ * 16 + i, i == value, 1);
}

static void paint(HDC dc, int w, int h)
{
    WCHAR value[16];
    pdc = dc;
    zone_n = 0;
    SetBkMode(dc, TRANSPARENT);
    GdipCreateFromHDC(dc, &gg);
    GdipSetSmoothingMode(gg, 4);
    GdipSetPixelOffsetMode(gg, 4);
    fill(rect(0, 0, w, h), active ? FRAME : FRAME_INACTIVE);
    fill(rect(S(BORDER), S(TITLE_H), w - 2 * S(BORDER), h - S(TITLE_H) - S(BORDER)), FACE);
    title_bar(w);

    /* left: preview and library */
    /* the settings keep their width; the preview and the library share whatever space is left */
    int x = S(BORDER) + S(6), y = S(TITLE_H) + S(8), bottom = h - S(BORDER) - S(STATUS_H) - S(8);
    int lw = w - 2 * x - S(10) - S(SIDE_W), ph = max(S(180), (bottom - y) * 56 / 100);
    group(rect(x, y, lw, ph), L"Preview");
    term = rect(x + S(9), y + S(20), lw - S(18), ph - S(30));
    terminal(term);
    int gy = y + ph + S(8), gh = bottom - gy;
    group(rect(x, gy, lw, gh), L"Library");
    RECT field = rect(x + S(9), gy + S(20), lw - S(18), gh - S(20) - S(41));
    library(field);
    RECT add = rect(field.right - S(100), field.bottom + S(8), S(100), S(23));
    button(add, L"Add image...", Z_ADD, 1);
    button(rect(add.left - S(83), add.top, S(75), S(23)), L"Remove", Z_REMOVE, in_use() >= 0);

    /* right: settings */
    int rx = x + lw + S(10), rw = w - S(BORDER) - S(6) - rx, ix = rx + S(9), iw = rw - S(18);
    group(rect(rx, y, rw, S(70)), L"Wallpaper");
    check(ix, y + S(20), iw, L"Show ASCII wallpaper", Z_ON, on, 0);
    check(ix, y + S(43), iw, L"Start with Windows", Z_START, autostart(), 0);
    y += S(78);
    group(rect(rx, y, rw, S(84)), L"Detail");
    text(L"Columns:", rect(ix, y + S(20), iw, S(16)), f_ui, FORE, DT_SINGLELINE);
    wsprintfW(value, L"%d", COLUMNS[columns]);
    text(value, rect(ix, y + S(20), iw, S(16)), f_ui, FORE, DT_SINGLELINE | DT_RIGHT);
    slider(rect(ix, y + S(38), iw, S(22)));
    text(L"Less detail", rect(ix, y + S(62), iw, S(14)), f_small, 0x8A8A8A, DT_SINGLELINE);
    text(L"More detail", rect(ix, y + S(62), iw, S(14)), f_small, 0x8A8A8A, DT_SINGLELINE | DT_RIGHT);
    y += S(92);
    group(rect(rx, y, rw, S(112)), L"Style");
    text(L"Characters:", rect(ix, y + S(20), iw, S(16)), f_ui, FORE, DT_SINGLELINE);
    radios(ix, y + S(40), iw, 1, SET_NAMES, COUNT(SET_NAMES), charset);
    check(ix, y + S(86), iw, L"Glow behind letters", Z_GLOW, glow, 0);
    y += S(120);
    group(rect(rx, y, rw, S(92)), L"Motion");
    radios(ix, y + S(20), iw, 2, MOTIONS, COUNT(MOTIONS), motion);
    y += S(100);
    group(rect(rx, y, rw, S(70)), L"Cursor effect");
    radios(ix, y + S(20), iw, 3, MOUSES, COUNT(MOUSES), mouse);

    status_bar(rect(S(BORDER), h - S(BORDER) - S(STATUS_H), w - 2 * S(BORDER), S(STATUS_H)));
    outline(rect(0, 0, w, h), active ? 0 : 0x4A4A4A);
    GdipDeleteGraphics(gg);
}

/* Repaints just the terminal, straight to the window: the rest stays as it is. */
static void paint_terminal(void)
{
    int w = term.right - term.left, h = term.bottom - term.top;
    HDC dc = GetDC(main_w), buf = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
    SelectObject(buf, bmp);
    SetBkMode(buf, TRANSPARENT);
    pdc = buf;
    terminal(rect(0, 0, w, h));
    BitBlt(dc, term.left, term.top, w, h, buf, 0, 0, SRCCOPY);
    DeleteDC(buf);
    DeleteObject(bmp);
    ReleaseDC(main_w, dc);
}

/* A screen point over the preview, turned into the matching point of the wallpaper. */
static int preview_point(POINT *p)
{
    POINT c = *p;
    RECT s = shown;
    if (!main_w || !wall) return 0;
    ScreenToClient(main_w, &c);
    OffsetRect(&s, term.left, term.top);
    if (!PtInRect(&s, c)) return 0;
    p->x = (c.x - s.left) * W / (s.right - s.left);
    p->y = (c.y - s.top) * H / (s.bottom - s.top);
    return 1;
}

static void slide_to(int x)
{
    int span = slider_r.right - slider_r.left - S(11), n = COUNT(COLUMNS) - 1;
    int v = ((x - slider_r.left - S(5)) * n + span / 2) / max(1, span);
    v = max(0, min(n, v));
    if (v != columns) { columns = v; refresh(); }
}

static void toggle_zoom(void);

static void act(int id)
{
    HCURSOR old = SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_WAIT));  /* redrawing the wallpaper can take a moment */
    if (id == Z_CLOSE) { DestroyWindow(main_w); return; }
    if (id == Z_MIN) ShowWindow(main_w, SW_MINIMIZE);
    else if (id == Z_MAX) toggle_zoom();
    else if (id == Z_ADD) add_image();
    else if (id == Z_REMOVE) { int i = in_use(); if (i >= 0) remove_image(i); }
    else if (id == Z_ON) { set_int(L"Wallpaper", on = !on); attach(); }
    else if (id == Z_GLOW) { set_int(L"Glow", glow = !glow); attach(); }
    else if (id == Z_START) set_autostart(!autostart());
    else if (id >= Z_RADIO) {
        int group_ = (id - Z_RADIO) / 16, v = (id - Z_RADIO) % 16;
        if (group_ == 1 && v != charset) { set_int(L"CharSet", charset = v); attach(); }
        if (group_ == 2) { set_int(L"Motion", motion = v); start_motion(); }
        if (group_ == 3) { set_int(L"Mouse", mouse = v); start_motion(); }
    } else if (id >= Z_CARD) {
        WCHAR path[MAX_PATH];
        lib_path(path, items[id - Z_CARD].name);
        if (lstrcmpiW(path, image) || !on) use_image(path);
    }
    SetCursor(old);
    refresh();
}

/* Maximized by hand, to the work area of the monitor: a frameless window would cover the taskbar. */
static void toggle_zoom(void)
{
    MONITORINFO mi = { sizeof mi };
    RECT r = restore_r;
    if (!zoomed) {
        GetWindowRect(main_w, &restore_r);
        GetMonitorInfoW(MonitorFromWindow(main_w, MONITOR_DEFAULTTONEAREST), &mi);
        r = mi.rcWork;
    }
    zoomed = !zoomed;
    SetWindowPos(main_w, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

/* Rounded top corners, like the Luna frame. */
static void shape_window(HWND h)
{
    RECT rc;
    GetWindowRect(h, &rc);
    int w = rc.right - rc.left, ht = rc.bottom - rc.top;
    if (zoomed) { SetWindowRgn(h, NULL, TRUE); return; }
    HRGN r = CreateRoundRectRgn(0, 0, w + 1, ht + 1, S(14), S(14)), bottom = CreateRectRgn(0, S(7), w, ht);
    CombineRgn(r, r, bottom, RGN_OR);
    DeleteObject(bottom);
    SetWindowRgn(h, r, TRUE);
}

static LRESULT CALLBACK main_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    int x = (short)LOWORD(l), y = (short)HIWORD(l);
    switch (msg) {
    case WM_CREATE: main_w = h; DragAcceptFiles(h, TRUE); SetTimer(h, 1, FRAME_MS, NULL); shape_window(h); return 0;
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
    case WM_TIMER:  /* blink the command line caret, keep the preview moving */
        if (IsIconic(h)) return 0;
        if (++ticks % 6 == 0) caret = !caret;
        if (ticks % 6 == 0 || (back && wall)) paint_terminal();
        return 0;
    case WM_ACTIVATE: active = LOWORD(w) != WA_INACTIVE; refresh(); return 0;
    case WM_NCHITTEST: {  /* the edges resize, our own title bar drags the window */
        POINT p = { x, y };
        RECT rc;
        ScreenToClient(h, &p);
        GetClientRect(h, &rc);
        if (!zoomed) {
            int g = S(6), l_ = p.x < g, r_ = p.x >= rc.right - g, t_ = p.y < g, b_ = p.y >= rc.bottom - g;
            if (t_ && l_) return HTTOPLEFT;
            if (t_ && r_) return HTTOPRIGHT;
            if (b_ && l_) return HTBOTTOMLEFT;
            if (b_ && r_) return HTBOTTOMRIGHT;
            if (l_) return HTLEFT;
            if (r_) return HTRIGHT;
            if (t_) return HTTOP;
            if (b_) return HTBOTTOM;
        }
        return p.y < S(TITLE_H) && p.x < rc.right - S(75) ? HTCAPTION : HTCLIENT;
    }
    case WM_NCLBUTTONDBLCLK:
        if (w != HTCAPTION) break;
        toggle_zoom();
        return 0;
    case WM_WINDOWPOSCHANGING: {  /* never smaller than what fits the settings */
        WINDOWPOS *wp = (WINDOWPOS *)l;
        if (!(wp->flags & SWP_NOSIZE) && !IsIconic(h)) { wp->cx = max(wp->cx, S(MIN_W)); wp->cy = max(wp->cy, S(MIN_H)); }
        break;
    }
    case WM_SIZE: shape_window(h); refresh(); return 0;
    case WM_MOUSEMOVE: {
        if (dragging) { slide_to(x); return 0; }
        int id = hit(x, y);
        if (!tracking) { TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h }; tracking = TrackMouseEvent(&tme); }
        if (id != hover) { hover = id; refresh(); }
        return 0;
    }
    case WM_MOUSELEAVE: tracking = 0; hover = 0; refresh(); return 0;
    case WM_LBUTTONDOWN:
        pressed = hit(x, y);
        if (pressed == Z_SLIDER) { dragging = 1; slide_start = columns; SetCapture(h); slide_to(x); }
        refresh();
        return 0;
    case WM_LBUTTONUP: {
        if (dragging) {  /* redraw the wallpaper once, when the thumb is let go */
            dragging = pressed = 0;
            ReleaseCapture();
            if (columns != slide_start) {
                HCURSOR old = SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_WAIT));
                set_int(L"ColumnsIndex", columns);
                attach();
                SetCursor(old);
            }
            refresh();
            return 0;
        }
        int id = hit(x, y);
        if (id && id == pressed) act(id);
        pressed = 0;
        refresh();
        return 0;
    }
    case WM_MOUSEWHEEL: scroll -= GET_WHEEL_DELTA_WPARAM(w) * S(50) / WHEEL_DELTA; refresh(); return 0;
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
        HFONT fonts[] = { f_ui, f_small, f_title, f_mono };
        for (int i = 0; i < COUNT(fonts); i++) DeleteObject(fonts[i]);
        DestroyIcon(logo);
        free_library();
        main_w = NULL;
        hover = tracking = dragging = zoomed = 0;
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
        f_ui = ui_font(L"Tahoma", 11, FW_NORMAL);
        f_small = ui_font(L"Tahoma", 10, FW_NORMAL);
        f_title = ui_font(L"Trebuchet MS", 13, FW_BOLD);
        f_mono = ui_font(L"Lucida Console", 11, FW_NORMAL);
        logo = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, S(16), S(16), 0);
        load_library();
        RECT work;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        int w = S(WIN_W), h = S(WIN_H);
        CreateWindowExW(WS_EX_APPWINDOW, L"GlyphscapeMain", L"Glyphscape", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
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
