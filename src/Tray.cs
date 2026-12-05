using System;
using System.Runtime.InteropServices;

namespace Glyphscape
{
    // Notification-area icon and menu, backed by a hidden top-level window.
    // (Not a message-only window: those never get broadcasts like TaskbarCreated or WM_DISPLAYCHANGE.)
    sealed class Tray : Native, IDisposable
    {
        const uint CallbackMsg = WM_USER + 1;
        const int CmdQuit = 1, CmdWallpaper = 2, CmdChoose = 3, CmdGlow = 4, CmdColumnsBase = 100, CmdCharSetBase = 200, CmdMotionBase = 300, CmdMouseBase = 400;

        readonly WndProc proc;   // kept alive so the GC never collects the callback
        readonly uint taskbarCreated;
        readonly Wallpaper wallpaper;
        readonly IntPtr hwnd;
        NOTIFYICONDATA icon;

        public Tray(Wallpaper wallpaper)
        {
            this.wallpaper = wallpaper;
            proc = WindowProc;
            RegisterWindowClass("GlyphscapeTray", proc);
            hwnd = CreateWindowEx(0, "GlyphscapeTray", "Glyphscape", 0, 0, 0, 0, 0,
                IntPtr.Zero, IntPtr.Zero, GetModuleHandle(IntPtr.Zero), IntPtr.Zero);

            // Explorer broadcasts this after it restarts; the icon must be re-added then.
            taskbarCreated = RegisterWindowMessage("TaskbarCreated");

            icon = new NOTIFYICONDATA
            {
                cbSize = Marshal.SizeOf(typeof(NOTIFYICONDATA)),
                hWnd = hwnd,
                uID = 1,
                uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP,
                uCallbackMessage = CallbackMsg,
                hIcon = LoadIcon(IntPtr.Zero, IDI_APPLICATION),
                szTip = "Glyphscape"
            };
            Shell_NotifyIcon(NIM_ADD, ref icon);
        }

        IntPtr WindowProc(IntPtr h, uint msg, IntPtr w, IntPtr l)
        {
            if (msg == CallbackMsg)
            {
                uint mouse = (uint)l.ToInt64() & 0xFFFF;
                if (mouse == WM_RBUTTONUP || mouse == WM_LBUTTONUP) ShowMenu();
                return IntPtr.Zero;
            }
            if (msg == taskbarCreated && taskbarCreated != 0)
            {
                Shell_NotifyIcon(NIM_ADD, ref icon);
                wallpaper.Attach(); // the old wallpaper layer died with Explorer
                return IntPtr.Zero;
            }
            if (msg == WM_DISPLAYCHANGE)
            {
                wallpaper.Attach(); // resolution or monitors changed
                return IntPtr.Zero;
            }
            if (msg == WM_DESTROY)
            {
                PostQuitMessage(0);
                return IntPtr.Zero;
            }
            return DefWindowProc(h, msg, w, l);
        }

        void ShowMenu()
        {
            IntPtr menu = CreatePopupMenu();
            AppendMenu(menu, MF_STRING | (wallpaper.Enabled ? MF_CHECKED : 0), (UIntPtr)CmdWallpaper, "ASCII wallpaper");
            AppendMenu(menu, MF_STRING, (UIntPtr)CmdChoose, "Choose image...");
            AppendMenu(menu, MF_SEPARATOR, UIntPtr.Zero, null);

            IntPtr columns = CreatePopupMenu();
            for (int i = 0; i < Wallpaper.ColumnChoices.Length; i++)
            {
                int c = Wallpaper.ColumnChoices[i];
                AppendMenu(columns, MF_STRING | (c == wallpaper.Columns ? MF_CHECKED : 0), (UIntPtr)(uint)(CmdColumnsBase + i), c.ToString());
            }
            AppendMenu(menu, MF_POPUP, (UIntPtr)(ulong)columns.ToInt64(), "Columns");

            IntPtr sets = CreatePopupMenu();
            for (int i = 0; i < Converter.SetNames.Length; i++)
                AppendMenu(sets, MF_STRING | (i == wallpaper.CharSet ? MF_CHECKED : 0), (UIntPtr)(uint)(CmdCharSetBase + i), Converter.SetNames[i]);
            AppendMenu(menu, MF_POPUP, (UIntPtr)(ulong)sets.ToInt64(), "Characters");

            AppendMenu(menu, MF_STRING | (wallpaper.Glow ? MF_CHECKED : 0), (UIntPtr)CmdGlow, "Glow behind characters");

            IntPtr motion = CreatePopupMenu();
            for (int i = 0; i < Wallpaper.MotionNames.Length; i++)
                AppendMenu(motion, MF_STRING | (i == wallpaper.Motion ? MF_CHECKED : 0), (UIntPtr)(uint)(CmdMotionBase + i), Wallpaper.MotionNames[i]);
            AppendMenu(menu, MF_POPUP, (UIntPtr)(ulong)motion.ToInt64(), "Motion");

            IntPtr mouse = CreatePopupMenu();
            for (int i = 0; i < Wallpaper.MouseNames.Length; i++)
                AppendMenu(mouse, MF_STRING | (i == wallpaper.Mouse ? MF_CHECKED : 0), (UIntPtr)(uint)(CmdMouseBase + i), Wallpaper.MouseNames[i]);
            AppendMenu(menu, MF_POPUP, (UIntPtr)(ulong)mouse.ToInt64(), "Mouse");
            AppendMenu(menu, MF_SEPARATOR, UIntPtr.Zero, null);
            AppendMenu(menu, MF_STRING, (UIntPtr)CmdQuit, "Quit");

            POINT p;
            GetCursorPos(out p);
            SetForegroundWindow(hwnd); // required so the menu closes when clicking elsewhere
            int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, p.X, p.Y, 0, hwnd, IntPtr.Zero);
            DestroyMenu(menu);

            if (cmd == CmdQuit) DestroyWindow(hwnd);
            else if (cmd == CmdWallpaper) wallpaper.Enabled = !wallpaper.Enabled;
            else if (cmd == CmdGlow) wallpaper.Glow = !wallpaper.Glow;
            else if (cmd >= CmdColumnsBase && cmd < CmdColumnsBase + Wallpaper.ColumnChoices.Length)
                wallpaper.Columns = Wallpaper.ColumnChoices[cmd - CmdColumnsBase];
            else if (cmd >= CmdMouseBase && cmd < CmdMouseBase + Wallpaper.MouseNames.Length)
                wallpaper.Mouse = cmd - CmdMouseBase;
            else if (cmd >= CmdMotionBase && cmd < CmdMotionBase + Wallpaper.MotionNames.Length)
                wallpaper.Motion = cmd - CmdMotionBase;
            else if (cmd >= CmdCharSetBase && cmd < CmdCharSetBase + Converter.SetNames.Length)
                wallpaper.CharSet = cmd - CmdCharSetBase;
            else if (cmd == CmdChoose)
            {
                string path = PickImageFile(hwnd);
                if (path == null) return;
                wallpaper.ImagePath = path;
                if (!wallpaper.Enabled) wallpaper.Enabled = true;
            }
        }

        public void Dispose()
        {
            if (icon.hWnd != IntPtr.Zero) Shell_NotifyIcon(NIM_DELETE, ref icon);
            icon.hWnd = IntPtr.Zero;
        }
    }
}
