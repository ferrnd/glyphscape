using Microsoft.Win32;

namespace Glyphscape
{
    // A few values under HKCU\Software\Glyphscape. No config files, nothing to clean up on disk.
    static class Settings
    {
        const string Key = @"Software\Glyphscape";

        static int Get(string name, int fallback)
        {
            using (var key = Registry.CurrentUser.OpenSubKey(Key))
            {
                object v = key == null ? null : key.GetValue(name);
                return v is int ? (int)v : fallback;
            }
        }

        static void Set(string name, int value)
        {
            using (var key = Registry.CurrentUser.CreateSubKey(Key))
                key.SetValue(name, value, RegistryValueKind.DWord);
        }

        public static int Mode
        {
            get { return Get("Mode", 0); }
            set { Set("Mode", value); }
        }

        public static bool WallpaperOn
        {
            get { return Get("Wallpaper", 1) != 0; }
            set { Set("Wallpaper", value ? 1 : 0); }
        }

        public static bool Reactive
        {
            get { return Get("Reactive", 1) != 0; }
            set { Set("Reactive", value ? 1 : 0); }
        }
    }
}
