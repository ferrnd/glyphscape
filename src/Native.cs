using System;
using System.Runtime.InteropServices;
using System.Text;

namespace Glyphscape
{
    // Minimal Win32 surface used by the app. Classes inherit it to call Win32 unqualified
    // (the C# 5 compiler bundled with Windows has no "using static").
    abstract class Native
    {
        public delegate IntPtr WndProc(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
        public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);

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

        [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
        [StructLayout(LayoutKind.Sequential)] public struct SIZE { public int cx, cy; }
        [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }

        [StructLayout(LayoutKind.Sequential)]
        public struct MONITORINFO
        {
            public int cbSize;
            public RECT rcMonitor, rcWork;
            public uint dwFlags;
        }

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

        public const uint WM_DESTROY = 0x0002, WM_PAINT = 0x000F, WM_ERASEBKGND = 0x0014;
        public const uint WM_DISPLAYCHANGE = 0x007E, WM_COMMAND = 0x0111, WM_TIMER = 0x0113, WM_USER = 0x0400;
        public const uint WM_LBUTTONUP = 0x0202, WM_RBUTTONUP = 0x0205;
        public const uint WS_CHILD = 0x40000000, WS_VISIBLE = 0x10000000;
        public const uint NIM_ADD = 0, NIM_DELETE = 2;
        public const uint NIF_MESSAGE = 1, NIF_ICON = 2, NIF_TIP = 4;
        public const uint MF_STRING = 0, MF_GRAYED = 1, MF_CHECKED = 8, MF_POPUP = 0x10, MF_SEPARATOR = 0x800;
        public const uint TPM_RIGHTBUTTON = 2, TPM_RETURNCMD = 0x100;
        public const uint SRCCOPY = 0x00CC0020, BLACKNESS = 0x00000042;
        public const uint SPI_SETDESKWALLPAPER = 0x0014, SPI_GETDESKWALLPAPER = 0x0073;
        public static readonly IntPtr IDI_APPLICATION = new IntPtr(32512);

        // Registers a window class once; later calls with the same name are harmless no-ops.
        protected static void RegisterWindowClass(string name, WndProc proc)
        {
            var wc = new WNDCLASSEX
            {
                cbSize = Marshal.SizeOf(typeof(WNDCLASSEX)),
                lpfnWndProc = proc,
                hInstance = GetModuleHandle(IntPtr.Zero),
                lpszClassName = name
            };
            RegisterClassEx(ref wc);
        }

        protected static string ClassOf(IntPtr hWnd)
        {
            var sb = new StringBuilder(64);
            GetClassName(hWnd, sb, sb.Capacity);
            return sb.ToString();
        }

        [DllImport("user32", CharSet = CharSet.Unicode)] public static extern ushort RegisterClassEx(ref WNDCLASSEX wc);
        [DllImport("user32", CharSet = CharSet.Unicode)]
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
        [DllImport("user32")] public static extern IntPtr GetForegroundWindow();
        [DllImport("user32", CharSet = CharSet.Unicode)] public static extern uint RegisterWindowMessage(string name);
        [DllImport("user32", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string name);
        [DllImport("user32", CharSet = CharSet.Unicode)]
        public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, string name);
        [DllImport("user32")]
        public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint msg, IntPtr w, IntPtr l, uint flags, uint ms, out IntPtr result);
        [DllImport("user32")] public static extern bool EnumWindows(EnumProc proc, IntPtr lParam);
        [DllImport("user32", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr hWnd, StringBuilder sb, int max);
        [DllImport("user32")] public static extern bool GetClientRect(IntPtr hWnd, out RECT r);
        [DllImport("user32")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
        [DllImport("user32")] public static extern bool ValidateRect(IntPtr hWnd, IntPtr r);
        [DllImport("user32")] public static extern IntPtr MonitorFromWindow(IntPtr hWnd, uint flags);
        [DllImport("user32")] public static extern bool GetMonitorInfo(IntPtr mon, ref MONITORINFO mi);
        [DllImport("user32")] public static extern UIntPtr SetTimer(IntPtr hWnd, UIntPtr id, uint ms, IntPtr proc);
        [DllImport("user32")] public static extern bool KillTimer(IntPtr hWnd, UIntPtr id);
        [DllImport("user32")] public static extern IntPtr GetDC(IntPtr hWnd);
        [DllImport("user32")] public static extern int ReleaseDC(IntPtr hWnd, IntPtr dc);
        [DllImport("user32")] public static extern bool SetProcessDPIAware();
        [DllImport("user32")] public static extern IntPtr WindowFromPoint(POINT p);
        [DllImport("user32")] public static extern bool ScreenToClient(IntPtr hWnd, ref POINT p);
        [DllImport("user32")] public static extern short GetAsyncKeyState(int key);
        [DllImport("user32", CharSet = CharSet.Unicode)]
        public static extern bool SystemParametersInfo(uint action, uint param, StringBuilder value, uint winIni);

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct OPENFILENAME
        {
            public int lStructSize;
            public IntPtr hwndOwner, hInstance;
            public string lpstrFilter;
            public IntPtr lpstrCustomFilter;
            public int nMaxCustFilter, nFilterIndex;
            public IntPtr lpstrFile;
            public int nMaxFile;
            public IntPtr lpstrFileTitle;
            public int nMaxFileTitle;
            public string lpstrInitialDir, lpstrTitle;
            public int Flags;
            public short nFileOffset, nFileExtension;
            public string lpstrDefExt;
            public IntPtr lCustData, lpfnHook;
            public string lpTemplateName;
            public IntPtr pvReserved;
            public int dwReserved, FlagsEx;
        }

        // The standard Windows "Open" dialog, filtered to images. Returns null if cancelled.
        protected static string PickImageFile(IntPtr owner)
        {
            const int max = 1024;
            IntPtr buffer = Marshal.AllocHGlobal(max * 2);
            try
            {
                Marshal.WriteInt16(buffer, 0);
                var ofn = new OPENFILENAME
                {
                    lStructSize = Marshal.SizeOf(typeof(OPENFILENAME)),
                    hwndOwner = owner,
                    lpstrFilter = "Images\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff\0All files\0*.*\0\0",
                    lpstrFile = buffer,
                    nMaxFile = max,
                    lpstrTitle = "Choose an image for Glyphscape",
                    Flags = 0x1000 | 0x8 // OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR
                };
                return GetOpenFileName(ref ofn) ? Marshal.PtrToStringUni(buffer) : null;
            }
            finally { Marshal.FreeHGlobal(buffer); }
        }

        [DllImport("comdlg32", CharSet = CharSet.Unicode)] public static extern bool GetOpenFileName(ref OPENFILENAME ofn);
        [DllImport("gdi32")] public static extern IntPtr CreateCompatibleDC(IntPtr dc);
        [DllImport("gdi32")] public static extern IntPtr CreateCompatibleBitmap(IntPtr dc, int w, int h);
        [DllImport("gdi32")] public static extern IntPtr SelectObject(IntPtr dc, IntPtr obj);
        [DllImport("gdi32")] public static extern bool DeleteObject(IntPtr obj);
        [DllImport("gdi32")] public static extern bool DeleteDC(IntPtr dc);
        [DllImport("gdi32")] public static extern bool BitBlt(IntPtr dst, int x, int y, int w, int h, IntPtr src, int sx, int sy, uint rop);
        [DllImport("gdi32")]
        public static extern bool StretchBlt(IntPtr dst, int x, int y, int w, int h, IntPtr src, int sx, int sy, int sw, int sh, uint rop);
        [DllImport("gdi32")] public static extern int SetStretchBltMode(IntPtr dc, int mode);
        [DllImport("gdi32")] public static extern bool PatBlt(IntPtr dc, int x, int y, int w, int h, uint rop);
        [DllImport("gdi32")] public static extern uint SetTextColor(IntPtr dc, uint color);
        [DllImport("gdi32")] public static extern int SetBkMode(IntPtr dc, int mode);
        [DllImport("gdi32")] public static extern uint SetBkColor(IntPtr dc, uint color);
        [DllImport("gdi32")] public static extern uint GetPixel(IntPtr dc, int x, int y);
        [DllImport("gdi32", CharSet = CharSet.Unicode)]
        public static extern IntPtr CreateFont(int h, int w, int esc, int orient, int weight, uint italic, uint underline,
            uint strike, uint charset, uint outPrec, uint clipPrec, uint quality, uint pitch, string face);
        [DllImport("gdi32", CharSet = CharSet.Unicode, EntryPoint = "GetTextExtentPoint32W")]
        public static extern bool GetTextExtentPoint32(IntPtr dc, string s, int n, out SIZE size);
        [DllImport("gdi32", EntryPoint = "TextOutW")]
        public static extern unsafe bool TextOut(IntPtr dc, int x, int y, char* s, int n);

        [DllImport("shell32", CharSet = CharSet.Unicode)]
        public static extern bool Shell_NotifyIcon(uint msg, ref NOTIFYICONDATA data);
        [DllImport("kernel32")] public static extern IntPtr GetModuleHandle(IntPtr name);
        [DllImport("kernel32")] public static extern IntPtr GetCurrentProcess();
        [DllImport("psapi")] public static extern bool EmptyWorkingSet(IntPtr process);
    }
}
