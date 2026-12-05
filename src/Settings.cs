using Microsoft.Win32;

namespace Glyphscape
{
    // A few values under HKCU\Software\Glyphscape. No config files, nothing to clean up on disk.
    static class Settings
    {
        const string Key = @"Software\Glyphscape";

        static object Get(string name)
        {
            using (var key = Registry.CurrentUser.OpenSubKey(Key))
                return key == null ? null : key.GetValue(name);
        }

        static void Set(string name, object value, RegistryValueKind kind)
        {
            using (var key = Registry.CurrentUser.CreateSubKey(Key))
                key.SetValue(name, value, kind);
        }

        public static bool WallpaperOn
        {
            get { object v = Get("Wallpaper"); return !(v is int) || (int)v != 0; }
            set { Set("Wallpaper", value ? 1 : 0, RegistryValueKind.DWord); }
        }

        public static bool Glow
        {
            get { object v = Get("Glow"); return !(v is int) || (int)v != 0; }
            set { Set("Glow", value ? 1 : 0, RegistryValueKind.DWord); }
        }

        public static int Columns
        {
            get { object v = Get("Columns"); return v is int ? (int)v : 200; }
            set { Set("Columns", value, RegistryValueKind.DWord); }
        }

        // Index into Converter.Sets.
        public static int CharSet
        {
            get { object v = Get("CharSet"); return v is int ? (int)v : 0; }
            set { Set("CharSet", value, RegistryValueKind.DWord); }
        }

        // Index into Wallpaper.MotionNames (0 = still).
        public static int Motion
        {
            get { object v = Get("Motion"); return v is int ? (int)v : 0; }
            set { Set("Motion", value, RegistryValueKind.DWord); }
        }

        // Index into Wallpaper.MouseNames (0 = off).
        public static int Mouse
        {
            get { object v = Get("Mouse"); return v is int ? (int)v : 1; }
            set { Set("Mouse", value, RegistryValueKind.DWord); }
        }

        // null until the user picks an image.
        public static string ImagePath
        {
            get { return Get("Image") as string; }
            set { Set("Image", value, RegistryValueKind.String); }
        }
    }
}
