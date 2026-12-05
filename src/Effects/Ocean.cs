using System;

namespace Glyphscape
{
    // Rolling waves: drifting noise mixed with a slow travelling swell, rings that spread from
    // the cursor, and a school of fish that live in it.
    sealed class Ocean : IEffect
    {
        const string Ramp = " .,-~=*#";
        static readonly uint[] palette =
        {
            0, Grid.Rgb(10, 25, 60), Grid.Rgb(15, 40, 90), Grid.Rgb(20, 60, 120), Grid.Rgb(30, 90, 160),
            Grid.Rgb(50, 130, 190), Grid.Rgb(110, 180, 220), Grid.Rgb(210, 240, 255),
            Grid.Rgb(170, 230, 255),                                              // bubbles
            Grid.Rgb(255, 150, 60), Grid.Rgb(255, 210, 80), Grid.Rgb(255, 110, 140) // fish
        };

        readonly School school = new School();
        Noise noise;

        public string Name { get { return "Ocean"; } }
        public uint[] Palette { get { return palette; } }

        public void Reset(Grid g, Random rng)
        {
            noise = new Noise(rng.Next());
            school.Reset(g, rng, noise);
        }

        public void Step(Grid g, double t, Signals s)
        {
            double tide = (s.Ram - 0.5) * 0.25;     // fuller memory, higher water
            double swellAmp = 0.25 + s.Level * 0.35; // music makes the waves taller
            bool ripple = s.MouseOver;
            double mx = s.MouseX, my = s.MouseY;

            for (int y = 0; y < g.H; y++)
            {
                for (int x = 0; x < g.W; x++)
                {
                    double v = noise.Fbm(x * 0.045 + t * 0.04, y * 0.11 - t * 0.3, t * 0.1, 3);
                    double swell = 0.5 + 0.5 * Math.Sin(x * 0.07 + y * 0.3 - t * 1.2 + v * 5);
                    double k = (v * 0.75 + swell * swellAmp - 0.32 + tide) / 0.45;

                    if (ripple)
                    {
                        // Rings spreading out from the cursor, fading with distance.
                        double dx = x - mx, dy = (y - my) * 2;
                        double d2 = dx * dx + dy * dy;
                        if (d2 < 400)
                        {
                            double d = Math.Sqrt(d2);
                            k += Math.Sin(d * 0.9 - t * 7) * (1 - d / 20) * 0.35;
                        }
                    }

                    int level = Math.Max(0, Math.Min(7, (int)(k * 8)));
                    int i = y * g.W + x;
                    g.Chars[i] = Ramp[level];
                    g.Color[i] = (byte)level;
                }
            }

            school.Step(g, t, s);
            school.Draw(g);
        }
    }
}
