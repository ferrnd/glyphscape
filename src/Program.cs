using System;
using System.Threading;


namespace Glyphscape
{
    abstract class Program : Native
    {
        [STAThread]
        static void Main()
        {
            bool first;
            using (var single = new Mutex(true, "Glyphscape.SingleInstance", out first))
            {
                if (!first) return; // already running

                using (var tray = new Tray())
                {
                    // Idle apps should not hold on to startup memory.
                    EmptyWorkingSet(GetCurrentProcess());

                    MSG msg;
                    while (GetMessage(out msg, IntPtr.Zero, 0, 0) > 0)
                    {
                        TranslateMessage(ref msg);
                        DispatchMessage(ref msg);
                    }
                }
            }
        }
    }
}
