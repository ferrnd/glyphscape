using System;
using System.Text;

namespace Glyphscape
{
    // A child window of Explorer's wallpaper layer (WorkerW), so it sits behind the desktop icons.
    // The ASCII image is drawn once into a memory bitmap; after that the window only repaints
    // from it when Windows asks, so a still wallpaper costs no CPU at all.
    sealed class Wallpaper : Native, IDisposable
    {
        public static readonly int[] ColumnChoices = { 80, 120, 160, 200, 240, 320 };
        const string ClassName = "GlyphscapeWallpaper";

        readonly WndProc proc;
        IntPtr hwnd, memDc, bitmap, oldBitmap;
        int width, height;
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

            // The image decoder is only needed once; hand its memory back.
            GC.Collect();
            EmptyWorkingSet(GetCurrentProcess());
        }

        public void Detach()
        {
            if (hwnd == IntPtr.Zero) return;
            DestroyWindow(hwnd);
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

        unsafe void Draw()
        {
            PatBlt(memDc, 0, 0, width, height, BLACKNESS);
            // DEFAULT_CHARSET, ANTIALIASED_QUALITY, FIXED_PITCH
            // Consolas glyphs are about 0.55 em wide: pick the size that gives the chosen column count.
            int fontHeight = Math.Max(6, (int)Math.Round(width / (double)Math.Max(20, Settings.Columns) / 0.55));
            IntPtr font = CreateFont(-fontHeight, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 4, 1, "Consolas");
            IntPtr oldFont = SelectObject(memDc, font);
            SetBkMode(memDc, 1); // transparent

            SIZE cell;
            GetTextExtentPoint32(memDc, "M", 1, out cell);
            int cw = Math.Max(1, cell.cx), ch = Math.Max(1, cell.cy);
            int cols = width / cw + 1, rows = height / ch + 1;

            AsciiArt art = null;
            try
            {
                string ramp = Converter.Sets[CharSet];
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

            SelectObject(memDc, oldFont);
            DeleteObject(font);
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
            if (msg == WM_ERASEBKGND) return new IntPtr(1);
            if (msg == WM_PAINT) { ValidateRect(h, IntPtr.Zero); Present(); return IntPtr.Zero; }
            return DefWindowProc(h, msg, w, l);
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
