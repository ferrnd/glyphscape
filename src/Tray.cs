using System;
using System.Runtime.InteropServices;


namespace Glyphscape
{
    // Notification-area icon backed by a hidden message-only window.
    sealed class Tray : Native, IDisposable
    {
        const uint CallbackMsg = WM_USER + 1;
        const int CmdQuit = 1;

        readonly WndProc proc;   // kept alive so the GC never collects the callback
        readonly uint taskbarCreated;
        IntPtr hwnd;
        NOTIFYICONDATA icon;

        public Tray()
        {
            proc = WindowProc;
            IntPtr inst = GetModuleHandle(IntPtr.Zero);
            var wc = new WNDCLASSEX
            {
                cbSize = Marshal.SizeOf(typeof(WNDCLASSEX)),
                lpfnWndProc = proc,
                hInstance = inst,
                lpszClassName = "GlyphscapeTray"
            };
            RegisterClassEx(ref wc);
            hwnd = CreateWindowEx(0, wc.lpszClassName, "Glyphscape", 0, 0, 0, 0, 0,
                HWND_MESSAGE, IntPtr.Zero, inst, IntPtr.Zero);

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
            AppendMenu(menu, MF_STRING | MF_GRAYED, UIntPtr.Zero, "Glyphscape");
            AppendMenu(menu, MF_SEPARATOR, UIntPtr.Zero, null);
            AppendMenu(menu, MF_STRING, (UIntPtr)CmdQuit, "Quit");

            POINT p;
            GetCursorPos(out p);
            SetForegroundWindow(hwnd); // required so the menu closes when clicking elsewhere
            int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD, p.X, p.Y, 0, hwnd, IntPtr.Zero);
            DestroyMenu(menu);

            if (cmd == CmdQuit) DestroyWindow(hwnd);
        }

        public void Dispose()
        {
            if (icon.hWnd != IntPtr.Zero) Shell_NotifyIcon(NIM_DELETE, ref icon);
            icon.hWnd = IntPtr.Zero;
        }
    }
}
