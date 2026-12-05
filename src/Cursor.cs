using System;
using System.Collections.Generic;

namespace Glyphscape
{
    // Cursor effects. They only touch the cells near the cursor and its recent trail, and only those
    // cells are sent to the screen, so a still wallpaper stays almost free while you move the mouse.
    sealed partial class Wallpaper
    {
        public static readonly string[] MouseNames = { "Off", "Wind", "Wake", "Repel" };

        struct TrailPoint { public double X, Y, Born; }

        readonly List<TrailPoint> trail = new List<TrailPoint>();
        HashSet<int> painted = new HashSet<int>(), lastPainted = new HashSet<int>();
        double lastX = -1e9, lastY = -1e9;
        bool cursorWasOver;
        IntPtr blurDc, blurBitmap, oldBlur; // soft copy of the image for Wake

        public int Mouse
        {
            get { return Math.Max(0, Math.Min(MouseNames.Length - 1, Settings.Mouse)); }
            set { Settings.Mouse = value; StartMotion(); }
        }

        // Updates the cursor layer in backDc. fullFrame: the motion already rebuilt the whole frame.
        // Returns true and the area to repaint when any cell changed.
        bool CursorStep(bool fullFrame, out RECT dirty)
        {
            dirty = new RECT { Left = int.MaxValue, Top = int.MaxValue, Right = int.MinValue, Bottom = int.MinValue };
            if (art == null) return false;

            POINT p;
            GetCursorPos(out p);
            string cls = ClassOf(WindowFromPoint(p));
            bool over = cls == "SysListView32" || cls == "SHELLDLL_DefView" || cls == "WorkerW"
                     || cls == "Progman" || cls == ClassName; // on the bare desktop, not over a window
            ScreenToClient(hwnd, ref p);

            bool moved = over && Math.Abs(p.X - lastX) + Math.Abs(p.Y - lastY) >= cw;
            if (moved)
            {
                // Fill the whole path since the last frame (one point per cell), so fast moves leave
                // an unbroken trail. A jump from off the desktop starts fresh instead.
                double dx = p.X - lastX, dy = p.Y - lastY, dist = Math.Sqrt(dx * dx + dy * dy);
                int steps = cursorWasOver && dist < width ? Math.Max(1, (int)(dist / cw)) : 1;
                for (int n = 1; n <= steps; n++)
                    trail.Add(new TrailPoint { X = lastX + dx * n / steps, Y = lastY + dy * n / steps, Born = time });
                if (trail.Count > 400) trail.RemoveRange(0, trail.Count - 400);
                lastX = p.X;
                lastY = p.Y;
            }
            int mode = Mouse;
            double life = mode == 2 ? 0.9 : 0.5; // seconds a trail point lasts
            trail.RemoveAll(t => time - t.Born > life);

            // Repel only changes when the cursor does; nothing to do for a resting cursor on a still image.
            if (mode == 3 && !fullFrame && !moved && over == cursorWasOver) return false;
            cursorWasOver = over;
            if (mode == 2 && blurDc == IntPtr.Zero && trail.Count > 0) BuildBlur();

            painted.Clear();
            if (mode == 3) { if (over) Repel(p.X, p.Y, ref dirty); }
            else
            {
                int radius = mode == 2 ? 3 : 2;
                for (int n = trail.Count - 1; n >= 0; n--) // newest first, so fresh points win
                {
                    var t = trail[n];
                    Around(t.X, t.Y, radius, 1 - (time - t.Born) / life, mode, fullFrame, ref dirty);
                }
            }

            // Cells touched last frame but not this one go back to the plain image.
            foreach (int i in lastPainted)
            {
                if (painted.Contains(i)) continue;
                if (!fullFrame) Restore(i);
                Grow(ref dirty, i);
            }
            var swap = lastPainted; lastPainted = painted; painted = swap;
            return dirty.Right > dirty.Left;
        }

        void Around(double px, double py, int radius, double strength, int mode, bool fullFrame, ref RECT dirty)
        {
            int cx = (int)(px / cw), cy = (int)(py / ch);
            int ry = Math.Max(1, radius * cw / ch);
            for (int y = Math.Max(0, cy - ry); y <= Math.Min(rows - 1, cy + ry); y++)
            {
                for (int x = Math.Max(0, cx - radius); x <= Math.Min(cols - 1, cx + radius); x++)
                {
                    int i = y * cols + x;
                    if (painted.Contains(i)) continue;
                    double dx = x - cx, dy = (y - cy) * (double)ch / cw;
                    double d = Math.Sqrt(dx * dx + dy * dy) / radius;
                    if (d > 1) continue;
                    double k = strength * (1 - d * 0.6);
                    bool hit = mode == 1 ? Wind(i, k) : Wake(i, k);
                    if (hit) painted.Add(i);
                    else if (!fullFrame) Restore(i);
                    Grow(ref dirty, i);
                }
            }
        }

        // Wind: letters rustle like leaves; they are swapped for random characters or nudged aside.
        bool Wind(int i, double k)
        {
            if (rng.NextDouble() > k) return false;
            int x = (i % cols) * cw, y = (i / cols) * ch;
            if (rng.Next(10) < 3)
            {
                BitBlt(backDc, x, y, cw, ch, BaseDc, x + rng.Next(-cw / 2, cw / 2 + 1), y + rng.Next(-ch / 4, ch / 4 + 1), SRCCOPY);
                return true;
            }
            char c = ramp.Length > 1 ? ramp[1 + rng.Next(ramp.Length - 1)] : ramp[0];
            if (Settings.Glow) { SetBkMode(backDc, 2); SetBkColor(backDc, art.Glow[i]); }
            else { PatBlt(backDc, x, y, cw, ch, BLACKNESS); SetBkMode(backDc, 1); }
            SetTextColor(backDc, art.Colors[i]);
            unsafe { TextOut(backDc, x, y, &c, 1); }
            return true;
        }

        // Wake: like the water behind a boat, letters go soft and keep wobbling for a while.
        bool Wake(int i, double k)
        {
            if (rng.NextDouble() > k * 0.9) return false;
            int x = (i % cols) * cw, y = (i / cols) * ch;
            int dx = (int)(Math.Sin(time * 9 + i * 1.7) * k * cw * 0.7);
            int dy = (int)(Math.Cos(time * 7 + i * 0.9) * k * ch * 0.3);
            BitBlt(backDc, x, y, cw, ch, blurDc, x + dx, y + dy, SRCCOPY);
            return true;
        }

        // Repel: characters near the cursor are pushed outward, like a lens.
        void Repel(int px, int py, ref RECT dirty)
        {
            int radius = cw * 5;
            int x0 = Math.Max(0, (px - radius) / cw), x1 = Math.Min(cols - 1, (px + radius) / cw);
            int y0 = Math.Max(0, (py - radius) / ch), y1 = Math.Min(rows - 1, (py + radius) / ch);
            for (int y = y0; y <= y1; y++)
            {
                for (int x = x0; x <= x1; x++)
                {
                    double dx = x * cw + cw / 2 - px, dy = y * ch + ch / 2 - py;
                    double d = Math.Sqrt(dx * dx + dy * dy);
                    if (d >= radius || d < 1) continue;
                    double push = (1 - d / radius) * radius * 0.45;
                    int i = y * cols + x;
                    BitBlt(backDc, x * cw, y * ch, cw, ch, BaseDc,
                        x * cw - (int)(dx / d * push), y * ch - (int)(dy / d * push), SRCCOPY);
                    painted.Add(i);
                    Grow(ref dirty, i);
                }
            }
        }

        void Restore(int i)
        {
            int x = (i % cols) * cw, y = (i / cols) * ch;
            BitBlt(backDc, x, y, cw, ch, BaseDc, x, y, SRCCOPY);
        }

        void Grow(ref RECT r, int i)
        {
            int x = (i % cols) * cw, y = (i / cols) * ch;
            if (x < r.Left) r.Left = x;
            if (y < r.Top) r.Top = y;
            if (x + cw > r.Right) r.Right = x + cw;
            if (y + ch > r.Bottom) r.Bottom = y + ch;
        }

        // A blurred copy of the image: shrink it to a quarter and stretch it back, smoothing both ways.
        void BuildBlur()
        {
            blurDc = NewBuffer(out blurBitmap, out oldBlur);
            int sw = Math.Max(1, width / 4), sh = Math.Max(1, height / 4);
            IntPtr screen = GetDC(hwnd);
            IntPtr small = CreateCompatibleDC(screen);
            IntPtr bmp = CreateCompatibleBitmap(screen, sw, sh);
            ReleaseDC(hwnd, screen);
            IntPtr old = SelectObject(small, bmp);
            SetStretchBltMode(small, 4);  // HALFTONE: averages pixels
            StretchBlt(small, 0, 0, sw, sh, memDc, 0, 0, width, height, SRCCOPY);
            SetStretchBltMode(blurDc, 4);
            StretchBlt(blurDc, 0, 0, width, height, small, 0, 0, sw, sh, SRCCOPY);
            SelectObject(small, old);
            DeleteObject(bmp);
            DeleteDC(small);
        }
    }
}
