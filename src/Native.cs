using System;
using System.Runtime.InteropServices;

namespace Glyphscape
{
    // Minimal Win32 surface used by the app. Classes inherit it to call Win32 unqualified
    // (the C# 5 compiler bundled with Windows has no "using static").
    abstract class Native
    {
        public delegate IntPtr WndProc(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct WNDCLASSEX
        {
            public int cbSize;
            public uint style;
            public WndProc lpfnWndProc;
            public int cbClsExtra, cbWndExtra;
            public IntPtr hInstance, hIcon, hCursor, hbrBackground;
            public string lpszMenuName, lpszClassName;
            public IntPtr hIconSm;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct MSG
        {
            public IntPtr hwnd;
            public uint message;
            public IntPtr wParam, lParam;
            public uint time;
            public int x, y;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct POINT { public int X, Y; }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct NOTIFYICONDATA
        {
            public int cbSize;
            public IntPtr hWnd;
            public uint uID, uFlags, uCallbackMessage;
            public IntPtr hIcon;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string szTip;
            public uint dwState, dwStateMask;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string szInfo;
            public uint uVersion;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string szInfoTitle;
            public uint dwInfoFlags;
            public Guid guidItem;
            public IntPtr hBalloonIcon;
        }

        public const uint WM_DESTROY = 0x0002, WM_COMMAND = 0x0111, WM_USER = 0x0400;
        public const uint WM_LBUTTONUP = 0x0202, WM_RBUTTONUP = 0x0205;
        public const uint NIM_ADD = 0, NIM_DELETE = 2;
        public const uint NIF_MESSAGE = 1, NIF_ICON = 2, NIF_TIP = 4;
        public const uint MF_STRING = 0, MF_SEPARATOR = 0x800, MF_GRAYED = 1;
        public const uint TPM_RIGHTBUTTON = 2, TPM_RETURNCMD = 0x100;
        public static readonly IntPtr HWND_MESSAGE = new IntPtr(-3);
        public static readonly IntPtr IDI_APPLICATION = new IntPtr(32512);

        [DllImport("user32", CharSet = CharSet.Unicode, SetLastError = true)]
        public static extern ushort RegisterClassEx(ref WNDCLASSEX wc);
        [DllImport("user32", CharSet = CharSet.Unicode, SetLastError = true)]
        public static extern IntPtr CreateWindowEx(uint exStyle, string cls, string name, uint style,
            int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr param);
        [DllImport("user32")] public static extern bool DestroyWindow(IntPtr hWnd);
        [DllImport("user32")] public static extern IntPtr DefWindowProc(IntPtr hWnd, uint msg, IntPtr w, IntPtr l);
        [DllImport("user32")] public static extern int GetMessage(out MSG msg, IntPtr hWnd, uint min, uint max);
        [DllImport("user32")] public static extern bool TranslateMessage(ref MSG msg);
        [DllImport("user32")] public static extern IntPtr DispatchMessage(ref MSG msg);
        [DllImport("user32")] public static extern void PostQuitMessage(int code);
        [DllImport("user32")] public static extern IntPtr LoadIcon(IntPtr inst, IntPtr name);
        [DllImport("user32")] public static extern IntPtr CreatePopupMenu();
        [DllImport("user32")] public static extern bool DestroyMenu(IntPtr menu);
        [DllImport("user32", CharSet = CharSet.Unicode)]
        public static extern bool AppendMenu(IntPtr menu, uint flags, UIntPtr id, string text);
        [DllImport("user32")]
        public static extern int TrackPopupMenu(IntPtr menu, uint flags, int x, int y, int r, IntPtr hWnd, IntPtr rect);
        [DllImport("user32")] public static extern bool GetCursorPos(out POINT p);
        [DllImport("user32")] public static extern bool SetForegroundWindow(IntPtr hWnd);
        [DllImport("user32", CharSet = CharSet.Unicode)]
        public static extern uint RegisterWindowMessage(string name);
        [DllImport("shell32", CharSet = CharSet.Unicode)]
        public static extern bool Shell_NotifyIcon(uint msg, ref NOTIFYICONDATA data);
        [DllImport("kernel32")] public static extern IntPtr GetModuleHandle(IntPtr name);
        [DllImport("psapi")] public static extern bool EmptyWorkingSet(IntPtr process);
        [DllImport("kernel32")] public static extern IntPtr GetCurrentProcess();
    }
}
