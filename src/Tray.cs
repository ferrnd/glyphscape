using System;
using System.Runtime.InteropServices;

namespace Glyphscape
{
    // Notification-area icon and menu, backed by a hidden top-level window.
    // (Not a message-only window: those never get broadcasts like TaskbarCreated or WM_DISPLAYCHANGE.)
    sealed class Tray : Native, IDisposable
    {
        const uint CallbackMsg = WM_USER + 1;
        const int CmdQuit = 1, CmdWallpaper = 2, CmdReactive = 3, CmdModeBase = 100;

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
            AppendMenu(menu, MF_STRING | (wallpaper.Reactive ? MF_CHECKED : 0) | (wallpaper.Enabled ? 0 : MF_GRAYED),
                (UIntPtr)CmdReactive, "React to PC and music");
            AppendMenu(menu, MF_SEPARATOR, UIntPtr.Zero, null);
            for (int i = 0; i < wallpaper.Effects.Length; i++)
            {
                uint flags = MF_STRING | (i == wallpaper.Current ? MF_CHECKED : 0) | (wallpaper.Enabled ? 0 : MF_GRAYED);
                AppendMenu(menu, flags, (UIntPtr)(uint)(CmdModeBase + i), wallpaper.Effects[i].Name);
            }
            AppendMenu(menu, MF_SEPARATOR, UIntPtr.Zero, null);
            AppendMenu(menu, MF_STRING, (UIntPtr)CmdQuit, "Quit");

            POINT p;
            GetCursorPos(out p);
            SetForegroundWindow(hwnd); // required so the menu closes when clicking elsewhere
            int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, p.X, p.Y, 0, hwnd, IntPtr.Zero);
            DestroyMenu(menu);

            if (cmd == CmdQuit) DestroyWindow(hwnd);
            else if (cmd == CmdWallpaper) wallpaper.Enabled = !wallpaper.Enabled;
            else if (cmd == CmdReactive) wallpaper.Reactive = !wallpaper.Reactive;
            else if (cmd >= CmdModeBase && cmd < CmdModeBase + wallpaper.Effects.Length) wallpaper.SetEffect(cmd - CmdModeBase);
        }

        public void Dispose()
        {
            if (icon.hWnd != IntPtr.Zero) Shell_NotifyIcon(NIM_DELETE, ref icon);
            icon.hWnd = IntPtr.Zero;
        }
    }
}
