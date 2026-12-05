using System;
using System.Text;

namespace Glyphscape
{
    // A child window of Explorer's wallpaper layer (WorkerW), so it sits behind the desktop icons.
    // The ASCII image is drawn once into a memory bitmap; after that the window only repaints
    // from it when Windows asks, so a still wallpaper costs no CPU at all.
    // Motion never redraws the characters: it only moves pieces of that finished image around.
    sealed partial class Wallpaper : Native, IDisposable
    {
        public static readonly int[] ColumnChoices = { 80, 120, 160, 200, 240, 320 };
        public static readonly string[] MotionNames = { "Still", "Sway", "Wave", "Wobble", "Breathe", "Glitch" };
        const string ClassName = "GlyphscapeWallpaper";
        const uint FrameMs = 83;   // ~12 fps is plenty for a slow wave
        const uint CursorMs = 33;  // ~30 fps so cursor effects follow the hand
        uint motionDue;            // ms gathered toward the next motion frame
        const int Strip = 3;       // rows of pixels moved together
        const int ColumnStrip = 8; // columns are slower to move, so they go in wider strips
        static readonly UIntPtr TimerId = (UIntPtr)1;

        readonly WndProc proc;
        IntPtr hwnd, memDc, bitmap, oldBitmap;
        IntPtr backDc, backBitmap, oldBack; // frame being composed while moving
        IntPtr midDc, midBitmap, oldMid;    // extra pass for Wobble
        IntPtr frameDc, frameBitmap, oldFrame; // latest motion frame, without cursor effects
        readonly Random rng = new Random();
        int glitchFrames;
        double time;
        int width, height;
        AsciiArt art;          // kept so single cells can be repainted (cursor effects)
        IntPtr font, oldBackFont;
        int cw, ch, cols, rows; // cell size in pixels and grid size
        string ramp;
        bool enabled;
        string imagePath;

        public Wallpaper()
        {
            proc = WindowProc;
            RegisterWindowClass(ClassName, proc);
            enabled = Settings.WallpaperOn;
            imagePath = Settings.ImagePath ?? CurrentWindowsWallpaper();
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

        public bool Glow
        {
            get { return Settings.Glow; }
            set { Settings.Glow = value; Attach(); }
        }

        public int Columns
        {
            get { return Settings.Columns; }
            set { Settings.Columns = value; Attach(); }
        }

        public int CharSet
        {
            get { return Math.Max(0, Math.Min(Converter.Sets.Length - 1, Settings.CharSet)); }
            set { Settings.CharSet = value; Attach(); }
        }

        public int Motion
        {
            get { return Math.Max(0, Math.Min(MotionNames.Length - 1, Settings.Motion)); }
            set { Settings.Motion = value; StartMotion(); }
        }

        public string ImagePath
        {
            get { return imagePath; }
            set
            {
                imagePath = value;
                Settings.ImagePath = value;
                Attach();
            }
        }

        // (Re)creates the window and redraws; also used after display changes and Explorer restarts.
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

            Draw();
            Present();
            StartMotion();

            // The image decoder is only needed once; hand its memory back.
            GC.Collect();
            EmptyWorkingSet(GetCurrentProcess());
        }

        public void Detach()
        {
            if (hwnd == IntPtr.Zero) return;
            StopMotion();
            DestroyWindow(hwnd);
            if (font != IntPtr.Zero) DeleteObject(font);
            font = IntPtr.Zero;
            art = null;
            hwnd = IntPtr.Zero;
            SelectObject(memDc, oldBitmap);
            DeleteObject(bitmap);
            DeleteDC(memDc);
            RestoreDesktop();
        }

        public void Dispose()
        {
            Detach();
        }

        void StartMotion()
        {
            StopMotion();
            if (hwnd == IntPtr.Zero || (Motion == 0 && Mouse == 0)) return;
            backDc = NewBuffer(out backBitmap, out oldBack);
            if (font != IntPtr.Zero) oldBackFont = SelectObject(backDc, font);
            BitBlt(backDc, 0, 0, width, height, memDc, 0, 0, SRCCOPY);
            if (Motion != 0)
            {
                frameDc = NewBuffer(out frameBitmap, out oldFrame);
                SetStretchBltMode(frameDc, 3); // COLORONCOLOR: plain pixel copies when stretching
                BitBlt(frameDc, 0, 0, width, height, memDc, 0, 0, SRCCOPY);
            }
            if (Motion == 3) midDc = NewBuffer(out midBitmap, out oldMid); // Wobble works in two passes
            SetTimer(hwnd, TimerId, Mouse != 0 ? CursorMs : FrameMs, IntPtr.Zero);
        }

        IntPtr NewBuffer(out IntPtr bmp, out IntPtr old)
        {
            IntPtr screen = GetDC(hwnd);
            IntPtr dc = CreateCompatibleDC(screen);
            bmp = CreateCompatibleBitmap(screen, width, height);
            ReleaseDC(hwnd, screen);
            old = SelectObject(dc, bmp);
            return dc;
        }

        static void FreeBuffer(ref IntPtr dc, IntPtr bmp, IntPtr old)
        {
            if (dc == IntPtr.Zero) return;
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteDC(dc);
            dc = IntPtr.Zero;
        }

        void StopMotion()
        {
            if (backDc == IntPtr.Zero) return;
            KillTimer(hwnd, TimerId);
            if (font != IntPtr.Zero) SelectObject(backDc, oldBackFont);
            FreeBuffer(ref backDc, backBitmap, oldBack);
            FreeBuffer(ref blurDc, blurBitmap, oldBlur);
            trail.Clear();
            lastPainted.Clear();
            FreeBuffer(ref midDc, midBitmap, oldMid);
            FreeBuffer(ref frameDc, frameBitmap, oldFrame);
            Present();
        }

        // Builds the next motion frame in frameDc. Returns false when nothing changed (no repaint needed).
        bool Animate()
        {
            double amp = Math.Max(3, width / 300.0);
            switch (Motion)
            {
                case 1: ShiftRows(frameDc, memDc, amp); return true;
                case 2: ShiftColumns(frameDc, memDc, amp); return true;
                case 3: ShiftRows(midDc, memDc, amp * 0.8); ShiftColumns(frameDc, midDc, amp * 0.8); return true;
                case 4: Breathe(); return true;
                case 5: return Glitch();
            }
            return false;
        }

        // Each strip of rows slides sideways on two slow overlapping waves; the gap it leaves at the
        // edge is filled by stretching that edge's last column of pixels, so colours continue.
        void ShiftRows(IntPtr dst, IntPtr src, double amp)
        {
            for (int y = 0; y < height; y += Strip)
            {
                int dx = (int)Math.Round(amp * Math.Sin(time * 1.3 + y * 0.012)
                                       + amp * 0.5 * Math.Sin(time * 0.7 + y * 0.031));
                BitBlt(dst, dx, y, width, Strip, src, 0, y, SRCCOPY);
                if (dx > 0) StretchBlt(dst, 0, y, dx, Strip, src, 0, y, 1, Strip, SRCCOPY);
                else if (dx < 0) StretchBlt(dst, width + dx, y, -dx, Strip, src, width - 1, y, 1, Strip, SRCCOPY);
            }
        }

        // Same idea vertically: columns bob up and down.
        void ShiftColumns(IntPtr dst, IntPtr src, double amp)
        {
            for (int x = 0; x < width; x += ColumnStrip)
            {
                int dy = (int)Math.Round(amp * Math.Sin(time * 1.1 + x * 0.009)
                                       + amp * 0.5 * Math.Sin(time * 0.6 + x * 0.023));
                BitBlt(dst, x, dy, ColumnStrip, height, src, x, 0, SRCCOPY);
                if (dy > 0) StretchBlt(dst, x, 0, ColumnStrip, dy, src, x, 0, ColumnStrip, 1, SRCCOPY);
                else if (dy < 0) StretchBlt(dst, x, height + dy, ColumnStrip, -dy, src, x, height - 1, ColumnStrip, 1, SRCCOPY);
            }
        }

        // A slow zoom in and out around the centre, like the image is breathing.
        void Breathe()
        {
            double zoom = 1 + 0.03 * (0.5 - 0.5 * Math.Cos(time * 0.5));
            int sw = (int)(width / zoom), sh = (int)(height / zoom);
            StretchBlt(frameDc, 0, 0, width, height, memDc, (width - sw) / 2, (height - sh) / 2, sw, sh, SRCCOPY);
        }

        // Mostly still; now and then a few bands of the image jump sideways for a moment.
        bool Glitch()
        {
            if (glitchFrames > 0)
            {
                if (--glitchFrames == 0) { BitBlt(frameDc, 0, 0, width, height, memDc, 0, 0, SRCCOPY); return true; }
                return false;
            }
            if (rng.Next(25) != 0) return false; // about every two seconds
            BitBlt(frameDc, 0, 0, width, height, memDc, 0, 0, SRCCOPY);
            for (int n = 1 + rng.Next(4); n > 0; n--)
            {
                int y = rng.Next(height), h = 4 + rng.Next(40), dx = (rng.Next(2) == 0 ? -1 : 1) * (10 + rng.Next(60));
                BitBlt(frameDc, dx, y, width, h, memDc, 0, y, SRCCOPY);
                if (dx > 0) StretchBlt(frameDc, 0, y, dx, h, memDc, 0, y, 1, h, SRCCOPY);
                else StretchBlt(frameDc, width + dx, y, -dx, h, memDc, width - 1, y, 1, h, SRCCOPY);
            }
            glitchFrames = 2 + rng.Next(3);
            return true;
        }

        // True when a full-screen window (game, video, presentation) covers the monitor.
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

        unsafe void Draw()
        {
            PatBlt(memDc, 0, 0, width, height, BLACKNESS);
            // DEFAULT_CHARSET, ANTIALIASED_QUALITY, FIXED_PITCH
            // Consolas glyphs are about 0.55 em wide: pick the size that gives the chosen column count.
            int fontHeight = Math.Max(6, (int)Math.Round(width / (double)Math.Max(20, Settings.Columns) / 0.55));
            font = CreateFont(-fontHeight, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 4, 1, "Consolas");
            IntPtr oldFont = SelectObject(memDc, font);
            SetBkMode(memDc, 1); // transparent

            SIZE cell;
            GetTextExtentPoint32(memDc, "M", 1, out cell);
            cw = Math.Max(1, cell.cx);
            ch = Math.Max(1, cell.cy);
            cols = width / cw + 1;
            rows = height / ch + 1;

            art = null;
            try
            {
                ramp = Converter.Sets[CharSet];
                if (imagePath != null)
                    art = Converter.Convert(imagePath, cols, rows, (double)(cols * cw) / (rows * ch), ramp, Coverage(cw, ch, ramp), Settings.Glow);
            }
            catch (Exception) { } // missing or unreadable file: fall through to the hint below

            if (art == null)
            {
                const string hint = "Glyphscape: choose an image from the tray icon";
                SetTextColor(memDc, 0xAAAAAA);
                fixed (char* p = hint) TextOut(memDc, (width - hint.Length * cw) / 2, height / 2, p, hint.Length);
            }
            else
            {
                bool glow = Settings.Glow;
                if (glow) SetBkMode(memDc, 2); // opaque: TextOut paints the cell with the glow colour
                fixed (char* chars = art.Chars)
                {
                    for (int i = 0; i < art.Chars.Length; i++)
                    {
                        if (glow) SetBkColor(memDc, art.Glow[i]);
                        else if (chars[i] == ' ') continue;
                        SetTextColor(memDc, art.Colors[i]);
                        TextOut(memDc, (i % cols) * cw, (i / cols) * ch, chars + i, 1);
                    }
                }
            }

            SelectObject(memDc, oldFont); // the font is kept for cursor effects, freed in Detach
        }

        // How much of a cell each ramp character covers, measured by drawing it white on black
        // in the corner of the (still blank) frame and averaging the pixels.
        unsafe double[] Coverage(int cw, int ch, string ramp)
        {
            var result = new double[ramp.Length];
            SetTextColor(memDc, 0xFFFFFF);
            for (int i = 0; i < ramp.Length; i++)
            {
                PatBlt(memDc, 0, 0, cw, ch, BLACKNESS);
                char c = ramp[i];
                TextOut(memDc, 0, 0, &c, 1);
                long sum = 0;
                for (int y = 0; y < ch; y++)
                    for (int x = 0; x < cw; x++)
                        sum += (GetPixel(memDc, x, y) >> 8) & 0xFF;
                result[i] = sum / (255.0 * cw * ch);
            }
            PatBlt(memDc, 0, 0, cw, ch, BLACKNESS);
            return result;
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

        static string CurrentWindowsWallpaper()
        {
            var path = new StringBuilder(260);
            SystemParametersInfo(SPI_GETDESKWALLPAPER, (uint)path.Capacity, path, 0);
            if (path.Length > 0 && System.IO.File.Exists(path.ToString())) return path.ToString();
            // The original file may be gone; Windows keeps its own copy of the current wallpaper.
            string copy = Environment.ExpandEnvironmentVariables(@"%APPDATA%\Microsoft\Windows\Themes\TranscodedWallpaper");
            return System.IO.File.Exists(copy) ? copy : null;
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
            if (msg == WM_TIMER)
            {
                Tick();
                return IntPtr.Zero;
            }
            if (msg == WM_ERASEBKGND) return new IntPtr(1);
            if (msg == WM_PAINT) { ValidateRect(h, IntPtr.Zero); Present(); return IntPtr.Zero; }
            return DefWindowProc(h, msg, w, l);
        }

        void Tick()
        {
            if (DesktopHidden()) return; // nobody can see it: spend nothing
            uint tick = Mouse != 0 ? CursorMs : FrameMs;
            time += tick / 1000.0;
            // Motion keeps its own slower pace; the cursor layer runs on every tick.
            motionDue += tick;
            bool full = false;
            if (Motion != 0 && motionDue >= FrameMs)
            {
                motionDue = 0;
                full = Animate();
                if (full) BitBlt(backDc, 0, 0, width, height, frameDc, 0, 0, SRCCOPY);
            }
            RECT dirty = new RECT();
            bool touched = Mouse != 0 && CursorStep(full, out dirty);
            if (full) Present();
            else if (touched) Present(dirty);
        }

        // What a cell looks like without cursor effects: the current motion frame, or the still image.
        IntPtr BaseDc { get { return frameDc != IntPtr.Zero ? frameDc : memDc; } }

        void Present(RECT r)
        {
            IntPtr dc = GetDC(hwnd);
            BitBlt(dc, r.Left, r.Top, r.Right - r.Left, r.Bottom - r.Top, backDc, r.Left, r.Top, SRCCOPY);
            ReleaseDC(hwnd, dc);
        }

        void Present()
        {
            if (hwnd == IntPtr.Zero) return;
            IntPtr dc = GetDC(hwnd);
            BitBlt(dc, 0, 0, width, height, backDc != IntPtr.Zero ? backDc : memDc, 0, 0, SRCCOPY);
            ReleaseDC(hwnd, dc);
        }
    }
}
