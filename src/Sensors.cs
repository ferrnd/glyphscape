using System;
using System.Runtime.InteropServices;

namespace Glyphscape
{
    // What the effects react to. Neutral values make every effect behave as in "non-reactive" mode.
    sealed class Signals
    {
        public double Speed = 1;   // animation speed, driven by CPU load (0.6 .. 2.4)
        public double Ram = 0.5;   // memory load 0..1, drives density
        public double Level;       // smoothed audio level 0..1, drives brightness
        public bool Beat;          // true for one frame when the music hits

        public bool MouseOver;     // cursor is on the bare desktop (not over a window)
        public double MouseX, MouseY; // cursor position in grid cells
        public bool Click;         // true for one frame when the desktop is clicked

        public static readonly Signals Neutral = new Signals();

        public void CopyReactive(Signals from)
        {
            Speed = from.Speed;
            Ram = from.Ram;
            Level = from.Level;
            Beat = from.Beat;
        }
    }

    // Cheap system sampling: GetSystemTimes for CPU, GlobalMemoryStatusEx for RAM and the
    // audio endpoint's peak meter for music. The peak meter only reads a number Windows
    // already computes for the volume mixer; no audio is captured or processed.
    sealed class Sensors : Native, IDisposable
    {
        const int SystemEvery = 8;   // ~2 Hz at 15 fps
        const int DeviceEvery = 75;  // re-pick the default output every ~5 s (headphones, etc.)

        public readonly Signals Current = new Signals();

        long lastIdle, lastTotal;
        double cpu, average;
        int tick, beatCooldown;
        IAudioMeterInformation meter;

        public void Sample()
        {
            if (tick % DeviceEvery == 0) RefreshMeter();
            if (tick % SystemEvery == 0) SampleSystem();
            tick++;
            SampleAudio();
        }

        void SampleSystem()
        {
            long idle, kernel, user;
            if (GetSystemTimes(out idle, out kernel, out user))
            {
                long total = kernel + user; // kernel time includes idle time
                long dTotal = total - lastTotal, dIdle = idle - lastIdle;
                if (lastTotal != 0 && dTotal > 0)
                {
                    double load = 1.0 - (double)dIdle / dTotal;
                    cpu = cpu * 0.5 + Math.Max(0, Math.Min(1, load)) * 0.5;
                }
                lastIdle = idle;
                lastTotal = total;
            }
            Current.Speed = Math.Min(2.4, 0.6 + cpu * 1.8);

            var mem = new MEMORYSTATUSEX { dwLength = (uint)Marshal.SizeOf(typeof(MEMORYSTATUSEX)) };
            if (GlobalMemoryStatusEx(ref mem)) Current.Ram = mem.dwMemoryLoad / 100.0;
        }

        void SampleAudio()
        {
            float peak = 0;
            if (meter != null)
            {
                try { meter.GetPeakValue(out peak); }
                catch (COMException) { ReleaseMeter(); }
            }

            // Fast attack, slow release, plus a long-term average to spot beats.
            Current.Level = Math.Max(peak, Current.Level * 0.85);
            average = average * 0.97 + peak * 0.03;
            if (beatCooldown > 0) beatCooldown--;
            Current.Beat = beatCooldown == 0 && peak > average * 1.6 + 0.05;
            if (Current.Beat) beatCooldown = 4;
        }

        void RefreshMeter()
        {
            ReleaseMeter();
            try
            {
                var enumerator = (IMMDeviceEnumerator)new MMDeviceEnumerator();
                IMMDevice device;
                if (enumerator.GetDefaultAudioEndpoint(0 /* render */, 1 /* multimedia */, out device) == 0)
                {
                    Guid iid = typeof(IAudioMeterInformation).GUID;
                    object o;
                    if (device.Activate(ref iid, 1 /* CLSCTX_INPROC_SERVER */, IntPtr.Zero, out o) == 0)
                        meter = (IAudioMeterInformation)o;
                    Marshal.ReleaseComObject(device);
                }
                Marshal.ReleaseComObject(enumerator);
            }
            catch (COMException) { meter = null; } // no audio device: just stay silent
        }

        void ReleaseMeter()
        {
            if (meter != null) Marshal.ReleaseComObject(meter);
            meter = null;
        }

        public void Dispose()
        {
            ReleaseMeter();
        }

        [StructLayout(LayoutKind.Sequential)]
        struct MEMORYSTATUSEX
        {
            public uint dwLength, dwMemoryLoad;
            public ulong ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile,
                ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
        }

        [DllImport("kernel32")] static extern bool GetSystemTimes(out long idle, out long kernel, out long user);
        [DllImport("kernel32")] static extern bool GlobalMemoryStatusEx(ref MEMORYSTATUSEX mem);

        [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
        class MMDeviceEnumerator { }

        [ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IMMDeviceEnumerator
        {
            [PreserveSig] int EnumAudioEndpoints(int dataFlow, int stateMask, out IntPtr devices);
            [PreserveSig] int GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice device);
        }

        [ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IMMDevice
        {
            [PreserveSig] int Activate(ref Guid iid, int clsCtx, IntPtr activationParams,
                [MarshalAs(UnmanagedType.IUnknown)] out object instance);
        }

        [ComImport, Guid("C02216F6-8C67-4B5B-9D00-D008E73E0064"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IAudioMeterInformation
        {
            [PreserveSig] int GetPeakValue(out float peak);
        }
    }
}
