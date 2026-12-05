using System;
using System.Text;

namespace Glyphscape
{
    // A child window of Explorer's wallpaper layer (WorkerW), so it sits behind the desktop icons.
    // Each glyph is rasterised once with GDI; frames are then built by copying those glyph masks
    // straight into a pixel buffer, which is far cheaper than asking GDI to draw text every frame.
    sealed class Wallpaper : Native, IDisposable
    {
        // Frame intervals in ms (15, 12, 10, 8 fps). The app steps down when frames get expensive.
        static readonly uint[] Intervals = { 66, 83, 100, 125 };
        const int FontHeight = 16;
        const string ClassName = "GlyphscapeWallpaper";
        static readonly UIntPtr TimerId = (UIntPtr)1;

        public readonly IEffect[] Effects = { new Ocean(), new Fire(), new Rain(), new Life() };

        readonly WndProc proc;
        readonly Random rng = new Random(Guid.NewGuid().GetHashCode());
        readonly Sensors sensors = new Sensors();
        readonly uint[] lit = new uint[16]; // palette brightened by the music, rebuilt per frame
        readonly Signals frame = new Signals();
        double stepBudget, lastLevel;
        bool reactive;
        readonly uint[] pixelColor = new uint[16];
        readonly System.Diagnostics.Stopwatch clock = new System.Diagnostics.Stopwatch();
        IntPtr hwnd, memDc, bitmap, oldBitmap, bits;
        int width, height, cellW, cellH;
        byte[] glyphs; // 95 printable ASCII masks (cellW x cellH alpha each), from ' ' to '~'
        Grid grid;
        double time, load;
        int quality, sinceChange;
        int current;
        bool enabled;

        public Wallpaper()
        {
            proc = WindowProc;
            RegisterWindowClass(ClassName, proc);
            current = Math.Max(0, Math.Min(Effects.Length - 1, Settings.Mode));
            enabled = Settings.WallpaperOn;
            reactive = Settings.Reactive;
        }

        public int Current { get { return current; } }

        public bool Reactive
        {
            get { return reactive; }
            set { reactive = value; Settings.Reactive = value; }
        }

        public bool Enabled
        {
            get { return enabled; }
            set
            {
                enabled = value;
                Settings.WallpaperOn = value;
                if (value) Attach(); else Detach();
            }
        }

        public void SetEffect(int index)
        {
            current = index;
            Settings.Mode = index;
            if (grid != null) Effects[current].Reset(grid, rng);
        }

        // (Re)creates the window; also used after display changes and Explorer restarts.
        public void Attach()
        {
            Detach();
            if (!enabled) return;
            IntPtr host = FindWallpaperHost();
            if (host == IntPtr.Zero) return;

            RECT rc;
            GetClientRect(host, out rc);
            width = rc.Right - rc.Left;
            height = rc.Bottom - rc.Top;
            hwnd = CreateWindowEx(0, ClassName, "", WS_CHILD | WS_VISIBLE, 0, 0, width, height,
                host, IntPtr.Zero, GetModuleHandle(IntPtr.Zero), IntPtr.Zero);
            if (hwnd == IntPtr.Zero) return;

            BuildGlyphs();
            memDc = CreateCompatibleDC(IntPtr.Zero);
            bitmap = CreatePixelBuffer(memDc, width, height, out bits);
            oldBitmap = SelectObject(memDc, bitmap);

            grid = new Grid(width / cellW + 1, height / cellH + 1);
            Effects[current].Reset(grid, rng);

            quality = 0;
            load = 0;
            SetTimer(hwnd, TimerId, Intervals[quality], IntPtr.Zero);
        }

        public void Detach()
        {
            if (hwnd == IntPtr.Zero) return;
            KillTimer(hwnd, TimerId);
            DestroyWindow(hwnd);
            hwnd = IntPtr.Zero;
            SelectObject(memDc, oldBitmap);
            DeleteObject(bitmap);
            DeleteDC(memDc);
            grid = null;
            RestoreDesktop();
        }

        // Draws every printable ASCII character once, white on black, and keeps its coverage as alpha.
        unsafe void BuildGlyphs()
        {
            IntPtr dc = CreateCompatibleDC(IntPtr.Zero);
            // DEFAULT_CHARSET, ANTIALIASED_QUALITY, FIXED_PITCH
            IntPtr font = CreateFont(-FontHeight, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 4, 1, "Consolas");
            IntPtr oldFont = SelectObject(dc, font);
            SIZE cell;
            GetTextExtentPoint32(dc, "M", 1, out cell);
            cellW = Math.Max(1, cell.cx);
            cellH = Math.Max(1, cell.cy);

            IntPtr pix;
            IntPtr bmp = CreatePixelBuffer(dc, cellW, cellH, out pix);
            IntPtr oldBmp = SelectObject(dc, bmp);
            SetBkMode(dc, 1);
            SetTextColor(dc, 0xFFFFFF);

            int size = cellW * cellH;
            glyphs = new byte[95 * size];
            uint* src = (uint*)pix;
            for (int c = 0; c < 95; c++)
            {
                PatBlt(dc, 0, 0, cellW, cellH, BLACKNESS);
                char ch = (char)(32 + c);
                TextOut(dc, 0, 0, &ch, 1);
                GdiFlush();
                for (int i = 0; i < size; i++) glyphs[c * size + i] = (byte)(src[i] >> 8); // green channel
            }

            SelectObject(dc, oldBmp);
            SelectObject(dc, oldFont);
            DeleteObject(bmp);
            DeleteObject(font);
            DeleteDC(dc);
        }

        public void Dispose()
        {
            Detach();
            sensors.Dispose();
        }

        // Asks Explorer to create the WorkerW layer between the wallpaper and the icons, then finds it.
        static IntPtr FindWallpaperHost()
        {
            IntPtr progman = FindWindow("Progman", null);
            IntPtr ignored;
            SendMessageTimeout(progman, 0x052C, new IntPtr(0xD), new IntPtr(1), 0, 1000, out ignored);
            SendMessageTimeout(progman, 0x052C, IntPtr.Zero, IntPtr.Zero, 0, 1000, out ignored);

            // Windows 11 24H2+: the icons and the WorkerW are both children of Progman.
            if (FindWindowEx(progman, IntPtr.Zero, "SHELLDLL_DefView", null) != IntPtr.Zero)
                return FindWindowEx(progman, IntPtr.Zero, "WorkerW", null);

            // Older builds: the WorkerW is the top-level window right after the one holding the icons.
            IntPtr host = IntPtr.Zero;
            EnumWindows(delegate(IntPtr h, IntPtr l)
            {
                if (FindWindowEx(h, IntPtr.Zero, "SHELLDLL_DefView", null) != IntPtr.Zero)
                    host = FindWindowEx(IntPtr.Zero, h, "WorkerW", null);
                return true;
            }, IntPtr.Zero);
            return host;
        }

        // Re-applies the user's wallpaper so nothing of ours is left on screen.
        static void RestoreDesktop()
        {
            var path = new StringBuilder(260);
            SystemParametersInfo(SPI_GETDESKWALLPAPER, (uint)path.Capacity, path, 0);
            SystemParametersInfo(SPI_SETDESKWALLPAPER, 0, path, 0);
        }

        IntPtr WindowProc(IntPtr h, uint msg, IntPtr w, IntPtr l)
        {
            if (msg == WM_TIMER) { Tick(); return IntPtr.Zero; }
            if (msg == WM_ERASEBKGND) return new IntPtr(1);
            if (msg == WM_PAINT) { ValidateRect(h, IntPtr.Zero); Present(); return IntPtr.Zero; }
            return DefWindowProc(h, msg, w, l);
        }

        void Tick()
        {
            if (grid == null || DesktopHidden()) return; // nobody can see it: spend nothing

            Signals s = frame;
            if (reactive)
            {
                sensors.Sample();
                s.CopyReactive(sensors.Current);
            }
            else s.CopyReactive(Signals.Neutral);
            ReadMouse(s);

            // At most one simulation step per frame: a busy CPU makes time run faster, never
            // multiplies the work. Below speed 1 some frames skip the step entirely.
            clock.Restart();
            stepBudget += s.Speed;
            bool stepped = stepBudget >= 1;
            if (stepped)
            {
                time += stepBudget * Intervals[quality] / 1000.0;
                stepBudget = 0;
                Effects[current].Step(grid, time, s);
            }

            // Redraw only when something changed: a new step or the music fading in or out.
            if (stepped || s.Level > 0.01 || lastLevel > 0.01)
            {
                Render(s.Level);
                Present();
                Adapt(clock.Elapsed.TotalMilliseconds);
            }
            lastLevel = s.Level;
        }

        // Lowers the frame rate when frames take too long for this machine, raises it again when they don't.
        void Adapt(double ms)
        {
            load = load == 0 ? ms : load * 0.9 + ms * 0.1;
            if (++sinceChange < 30) return;
            uint interval = Intervals[quality];
            int next = quality;
            if (load > interval * 0.3 && quality < Intervals.Length - 1) next++;
            else if (load < interval * 0.1 && quality > 0) next--;
            if (next == quality) return;
            quality = next;
            sinceChange = 0;
            SetTimer(hwnd, TimerId, Intervals[quality], IntPtr.Zero);
        }

        bool wasDown;

        // Cursor position in cells, and whether it is on the bare desktop rather than over a window.
        void ReadMouse(Signals s)
        {
            POINT p;
            GetCursorPos(out p);
            string cls = ClassOf(WindowFromPoint(p));
            s.MouseOver = cls == "SysListView32" || cls == "SHELLDLL_DefView" || cls == "WorkerW"
                || cls == "Progman" || cls == ClassName;
            bool down = (GetAsyncKeyState(0x01) & 0x8000) != 0;
            s.Click = s.MouseOver && down && !wasDown;
            wasDown = down;
            ScreenToClient(hwnd, ref p);
            s.MouseX = (double)p.X / cellW;
            s.MouseY = (double)p.Y / cellH;
        }

        // Blends the effect's ramp (entries 0..7) toward its brightest entry as the music gets louder.
        // Extra entries (8+, e.g. creatures) keep their own colours.
        void Brighten(uint[] palette, double level)
        {
            double k = Math.Min(1, level) * 0.6;
            uint top = palette[7];
            for (int i = 0; i < palette.Length; i++)
            {
                uint c = palette[i];
                if (i > 7) { lit[i] = c; continue; }
                int r = (int)(c & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)((c >> 16) & 0xFF);
                r += (int)(((int)(top & 0xFF) - r) * k);
                g += (int)(((int)((top >> 8) & 0xFF) - g) * k);
                b += (int)(((int)((top >> 16) & 0xFF) - b) * k);
                lit[i] = Grid.Rgb(r, g, b);
            }
        }

        // True when a full-screen window (game, video, maximised app without taskbar) covers the monitor.
        static bool DesktopHidden()
        {
            IntPtr fg = GetForegroundWindow();
            if (fg == IntPtr.Zero) return false;
            string cls = ClassOf(fg);
            if (cls == "Progman" || cls == "WorkerW") return false;

            RECT r;
            GetWindowRect(fg, out r);
            var mi = new MONITORINFO { cbSize = System.Runtime.InteropServices.Marshal.SizeOf(typeof(MONITORINFO)) };
            GetMonitorInfo(MonitorFromWindow(fg, 2), ref mi);
            return r.Left <= mi.rcMonitor.Left && r.Top <= mi.rcMonitor.Top
                && r.Right >= mi.rcMonitor.Right && r.Bottom >= mi.rcMonitor.Bottom;
        }

        unsafe void Render(double level)
        {
            Brighten(Effects[current].Palette, level);
            int colorCount = Effects[current].Palette.Length;
            for (int c = 0; c < colorCount; c++)
            {
                uint v = lit[c]; // COLORREF 0x00BBGGRR -> pixel 0x00RRGGBB
                pixelColor[c] = ((v & 0xFF) << 16) | (v & 0xFF00) | ((v >> 16) & 0xFF);
            }

            GdiFlush();
            uint* dst = (uint*)bits;
            ulong* clear = (ulong*)bits;
            for (int i = 0, n = width * height / 2; i < n; i++) clear[i] = 0;
            if ((width * height & 1) != 0) dst[width * height - 1] = 0;

            int w = grid.W, h = grid.H, size = cellW * cellH;
            char[] chars = grid.Chars;
            byte[] colors = grid.Color;
            fixed (byte* atlas = glyphs)
            {
                for (int y = 0; y < h; y++)
                {
                    int py = y * cellH, rows = Math.Min(cellH, height - py);
                    if (rows <= 0) break;
                    for (int x = 0; x < w; x++)
                    {
                        int i = y * w + x, col = colors[i], g = chars[i] - 32;
                        if (col == 0 || col >= colorCount || g <= 0 || g >= 95) continue;
                        int px = x * cellW, cols = Math.Min(cellW, width - px);
                        if (cols <= 0) continue;

                        uint rgb = pixelColor[col];
                        uint r = rgb >> 16, gr = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
                        byte* mask = atlas + g * size;
                        for (int gy = 0; gy < rows; gy++)
                        {
                            uint* d = dst + (py + gy) * width + px;
                            byte* m = mask + gy * cellW;
                            for (int gx = 0; gx < cols; gx++)
                            {
                                uint a = m[gx];
                                if (a != 0) d[gx] = ((r * a >> 8) << 16) | ((gr * a >> 8) << 8) | (b * a >> 8);
                            }
                        }
                    }
                }
            }
        }

        void Present()
        {
            if (hwnd == IntPtr.Zero) return;
            IntPtr dc = GetDC(hwnd);
            BitBlt(dc, 0, 0, width, height, memDc, 0, 0, SRCCOPY);
            ReleaseDC(hwnd, dc);
        }
    }
}
