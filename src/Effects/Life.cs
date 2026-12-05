using System;

namespace Glyphscape
{
    // Conway's Game of Life with ageing cells and fading ghosts. Random "soups" are dropped
    // in regularly and whenever the board settles, so it never freezes or loops forever.
    sealed class Life : IEffect
    {
        static readonly uint[] palette =
        {
            0, Grid.Rgb(30, 20, 50), Grid.Rgb(60, 35, 90), Grid.Rgb(90, 50, 130), Grid.Rgb(120, 90, 200),
            Grid.Rgb(150, 130, 230), Grid.Rgb(190, 180, 250), Grid.Rgb(240, 235, 255)
        };

        Random rng;
        byte[] cells, next;
        ushort[] age;
        float[] ghost;
        int lastPopulation, stillSteps;
        double nextSoup;

        public string Name { get { return "Life"; } }
        public uint[] Palette { get { return palette; } }

        public void Reset(Grid g, Random r)
        {
            rng = r;
            int n = g.W * g.H;
            cells = new byte[n];
            next = new byte[n];
            age = new ushort[n];
            ghost = new float[n];
            for (int i = 0; i < n; i++) cells[i] = (byte)(rng.Next(100) < 22 ? 1 : 0);
            nextSoup = 0;
        }

        void DropSoup(Grid g)
        {
            int sw = 16, sh = 10;
            int ox = rng.Next(g.W), oy = rng.Next(g.H);
            for (int y = 0; y < sh; y++)
                for (int x = 0; x < sw; x++)
                    if (rng.Next(100) < 40)
                        cells[((oy + y) % g.H) * g.W + (ox + x) % g.W] = 1;
        }

        public void Step(Grid g, double t, Signals s)
        {
            int w = g.W, h = g.H, population = 0;

            for (int y = 0; y < h; y++)
            {
                int up = ((y + h - 1) % h) * w, row = y * w, down = ((y + 1) % h) * w;
                for (int x = 0; x < w; x++)
                {
                    int l = (x + w - 1) % w, r = (x + 1) % w;
                    int n = cells[up + l] + cells[up + x] + cells[up + r]
                          + cells[row + l] + cells[row + r]
                          + cells[down + l] + cells[down + x] + cells[down + r];
                    int i = row + x;
                    bool alive = n == 3 || (n == 2 && cells[i] == 1);
                    next[i] = (byte)(alive ? 1 : 0);
                    if (alive)
                    {
                        age[i] = cells[i] == 1 ? (ushort)Math.Min(age[i] + 1, 1000) : (ushort)0;
                        population++;
                    }
                    else
                    {
                        ghost[i] = cells[i] == 1 ? 1f : ghost[i] * 0.85f;
                    }
                }
            }
            var swap = cells; cells = next; next = swap;

            stillSteps = Math.Abs(population - lastPopulation) < w * h / 500 ? stillSteps + 1 : 0;
            lastPopulation = population;
            // Beats seed new life; fuller memory seeds it more often.
            if (stillSteps > 45 || t >= nextSoup || s.Beat)
            {
                DropSoup(g);
                stillSteps = 0;
                nextSoup = t + (2 + rng.NextDouble() * 3) * (1.5 - s.Ram);
            }

            for (int i = 0; i < w * h; i++)
            {
                if (cells[i] == 1)
                {
                    int a = age[i];
                    g.Chars[i] = a < 2 ? '@' : a < 10 ? 'O' : 'o';
                    g.Color[i] = (byte)(a < 2 ? 7 : a < 10 ? 6 : a < 40 ? 5 : 4);
                }
                else
                {
                    float f = ghost[i];
                    g.Chars[i] = '.';
                    g.Color[i] = (byte)(f > 0.5f ? 3 : f > 0.2f ? 2 : f > 0.06f ? 1 : 0);
                }
            }
        }
    }
}
