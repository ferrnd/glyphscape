using System;

namespace Glyphscape
{
    // Falling streams of glyphs with fading tails; every drop gets a random speed and restart.
    sealed class Rain : IEffect
    {
        const string Glyphs = "abcdefghijklmnopqrstuvwxyz0123456789$+-*/=%#&_()<>[]{}|;:?!^~";
        static readonly uint[] palette =
        {
            0, Grid.Rgb(0, 40, 10), Grid.Rgb(0, 70, 20), Grid.Rgb(0, 110, 30), Grid.Rgb(10, 150, 45),
            Grid.Rgb(30, 190, 60), Grid.Rgb(90, 230, 110), Grid.Rgb(210, 255, 220)
        };

        Random rng;
        float[] glow;
        double[] head, speed;

        public string Name { get { return "Rain"; } }
        public uint[] Palette { get { return palette; } }

        public void Reset(Grid g, Random r)
        {
            rng = r;
            glow = new float[g.W * g.H];
            head = new double[g.W];
            speed = new double[g.W];
            for (int x = 0; x < g.W; x++)
            {
                head[x] = rng.Next(-g.H * 2, g.H);
                speed[x] = NewSpeed();
            }
        }

        double NewSpeed() { return 0.25 + rng.NextDouble() * 0.9; }
        char RandomGlyph() { return Glyphs[rng.Next(Glyphs.Length)]; }

        public void Step(Grid g, double t, Signals s)
        {
            int w = g.W, h = g.H;

            // Fuller memory, longer tails.
            float fade = 0.80f + (float)s.Ram * 0.12f;
            for (int i = 0; i < glow.Length; i++) glow[i] *= fade;

            // Each beat starts a burst of fresh drops at the top.
            if (s.Beat)
                for (int n = w / 25; n > 0; n--)
                    head[rng.Next(w)] = 0;

            for (int x = 0; x < w; x++)
            {
                int before = (int)Math.Floor(head[x]);
                head[x] += speed[x];
                int after = (int)Math.Floor(head[x]);
                for (int y = Math.Max(0, before + 1); y <= Math.Min(h - 1, after); y++)
                {
                    int i = y * w + x;
                    glow[i] = 1f;
                    g.Chars[i] = RandomGlyph();
                }
                if (head[x] > h + 20)
                {
                    head[x] = -rng.Next(h);
                    speed[x] = NewSpeed();
                }
            }

            for (int i = 0; i < glow.Length; i++)
            {
                if (glow[i] < 0.03f) { g.Color[i] = 0; continue; }
                g.Color[i] = (byte)Math.Min(7, 1 + (int)(glow[i] * 6.99f));
                if (rng.Next(80) == 0) g.Chars[i] = RandomGlyph();
            }
        }
    }
}
