using System;
using System.Text;

namespace Glyphscape
{
    // A child window of Explorer's wallpaper layer (WorkerW), so it sits behind the desktop icons.
    // Frames are drawn with plain GDI text into a memory bitmap, one TextOut per colour per row.
    sealed class Wallpaper : Native, IDisposable
    {
        const int Fps = 15;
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
        IntPtr hwnd, memDc, bitmap, oldBitmap, font, oldFont;
        int width, height, cellW, cellH;
        Grid grid;
        char[] line;
        double time;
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

            IntPtr screen = GetDC(hwnd);
            memDc = CreateCompatibleDC(screen);
            bitmap = CreateCompatibleBitmap(screen, width, height);
            ReleaseDC(hwnd, screen);
            oldBitmap = SelectObject(memDc, bitmap);
            // DEFAULT_CHARSET, ANTIALIASED_QUALITY, FIXED_PITCH
            font = CreateFont(-FontHeight, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 4, 1, "Consolas");
            oldFont = SelectObject(memDc, font);
            SetBkMode(memDc, 1); // transparent

            SIZE cell;
            GetTextExtentPoint32(memDc, "M", 1, out cell);
            cellW = Math.Max(1, cell.cx);
            cellH = Math.Max(1, cell.cy);
            grid = new Grid(width / cellW + 1, height / cellH + 1);
            line = new char[grid.W];
            Effects[current].Reset(grid, rng);

            SetTimer(hwnd, TimerId, 1000 / Fps, IntPtr.Zero);
        }

        public void Detach()
        {
            if (hwnd == IntPtr.Zero) return;
            KillTimer(hwnd, TimerId);
            DestroyWindow(hwnd);
            hwnd = IntPtr.Zero;
            SelectObject(memDc, oldFont);
            SelectObject(memDc, oldBitmap);
            DeleteObject(font);
            DeleteObject(bitmap);
            DeleteDC(memDc);
            grid = null;
            RestoreDesktop();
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

            // CPU load sets how many simulation steps happen per frame (some frames get none).
            stepBudget = Math.Min(stepBudget + s.Speed, 3);
            bool stepped = false;
            while (stepBudget >= 1)
            {
                stepBudget -= 1;
                time += 1.0 / Fps;
                Effects[current].Step(grid, time, s);
                stepped = true;
            }

            // Redraw only when something changed: a new step or the music fading in or out.
            if (stepped || s.Level > 0.01 || lastLevel > 0.01)
            {
                Render(s.Level);
                Present();
            }
            lastLevel = s.Level;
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
            PatBlt(memDc, 0, 0, width, height, BLACKNESS);
            Brighten(Effects[current].Palette, level);
            uint[] palette = lit;
            int colorCount = Effects[current].Palette.Length;
            int w = grid.W, h = grid.H;
            char[] chars = grid.Chars;
            byte[] colors = grid.Color;

            fixed (char* p = line)
            {
                for (int c = 1; c < colorCount; c++)
                {
                    SetTextColor(memDc, palette[c]);
                    for (int y = 0; y < h; y++)
                    {
                        int row = y * w, last = -1;
                        for (int x = 0; x < w; x++)
                        {
                            if (colors[row + x] == c) { p[x] = chars[row + x]; last = x; }
                            else p[x] = ' ';
                        }
                        if (last >= 0) TextOut(memDc, 0, y * cellH, p, last + 1);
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
