using System;

namespace Glyphscape
{
    // Classic cellular fire: heat rises from a flickering base, drifts sideways and cools.
    sealed class Fire : IEffect
    {
        const string Ramp = " .:'^*%@";
        const int MaxHeat = 63;
        static readonly uint[] palette =
        {
            0, Grid.Rgb(60, 10, 5), Grid.Rgb(110, 20, 5), Grid.Rgb(170, 40, 5), Grid.Rgb(220, 80, 10),
            Grid.Rgb(250, 130, 20), Grid.Rgb(255, 190, 60), Grid.Rgb(255, 240, 180)
        };

        Random rng;
        Noise noise;
        int[] heat; // one extra row at the bottom is the fuel line

        public string Name { get { return "Fire"; } }
        public uint[] Palette { get { return palette; } }

        public void Reset(Grid g, Random r)
        {
            rng = r;
            noise = new Noise(r.Next());
            heat = new int[g.W * (g.H + 1)];
        }

        public void Step(Grid g, double t, Signals s)
        {
            int w = g.W, h = g.H;

            // The base breathes with noise so the flames grow and shrink across the screen.
            // Memory load feeds the fire; music and beats make it flare.
            double strength = 55 + s.Ram * 30 + s.Level * 20;
            int burst = s.Beat ? 18 : 0;
            for (int x = 0; x < w; x++)
            {
                double fuel = noise.Fbm(x * 0.03, t * 0.5, 0, 2);
                heat[h * w + x] = Math.Min(MaxHeat, (int)(fuel * strength) + rng.Next(12) + burst);
            }

            for (int y = 0; y < h; y++)
            {
                for (int x = 0; x < w; x++)
                {
                    int sx = Math.Max(0, Math.Min(w - 1, x + rng.Next(3) - 1));
                    int v = heat[(y + 1) * w + sx] - rng.Next(3);
                    heat[y * w + x] = v < 0 ? 0 : v;
                }
            }

            for (int i = 0; i < w * h; i++)
            {
                int level = heat[i] * 8 / (MaxHeat + 1);
                g.Chars[i] = Ramp[level];
                g.Color[i] = (byte)level;
            }
        }
    }
}
