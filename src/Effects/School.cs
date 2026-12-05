using System;
using System.Collections.Generic;

namespace Glyphscape
{
    // Glyph fish for the ocean. They wander on their own, notice the cursor when it is on the
    // desktop and close enough, swim after it and nibble at it. A click scares them away.
    sealed class School
    {
        // Colour indexes in the ocean palette.
        public const byte ColorBubble = 8, ColorFirst = 9; // fish use 9, 10, 11

        // Right-facing / left-facing sprites; the head is the last / first character.
        static readonly string[] Right = { "><>", "><))>", "><(((*>" };
        static readonly string[] Left = { "<><", "<((><", "<*)))><" };
        static readonly double[] Cruise = { 0.45, 0.35, 0.25 }; // small fish are quicker

        const double Sight = 28;       // cells; vertical distance counts double (cells are tall)
        const double BiteRange = 1.6;

        sealed class Fish
        {
            public double X, Y, Vx, Vy, Seed;
            public int Kind, Bite, Fear;
        }

        struct Bubble { public double X, Y; public int Life; }

        readonly List<Fish> fish = new List<Fish>();
        readonly List<Bubble> bubbles = new List<Bubble>();
        Random rng;
        Noise noise;

        public void Reset(Grid g, Random r, Noise n)
        {
            rng = r;
            noise = n;
            fish.Clear();
            bubbles.Clear();
            int count = Math.Max(4, g.W * g.H / 700);
            for (int i = 0; i < count; i++)
            {
                int kind = rng.Next(10) < 5 ? 0 : rng.Next(10) < 7 ? 1 : 2;
                fish.Add(new Fish
                {
                    X = rng.NextDouble() * g.W,
                    Y = 1 + rng.NextDouble() * (g.H - 2),
                    Vx = rng.Next(2) == 0 ? -Cruise[kind] : Cruise[kind],
                    Seed = rng.NextDouble() * 1000,
                    Kind = kind
                });
            }
        }

        public void Step(Grid g, double t, Signals s)
        {
            foreach (var f in fish)
            {
                // Default: a slow, noise-driven meander.
                double angle = (noise.Get(f.Seed, t * 0.15, 7.7) - 0.5) * Math.PI * 3;
                double cruise = Cruise[f.Kind];
                double tx = Math.Cos(angle) * cruise, ty = Math.Sin(angle) * cruise * 0.35;
                if (f.Bite > 0) f.Bite--;

                if (s.MouseOver)
                {
                    // Each fish aims at its own spot around the cursor so they crowd instead of stacking.
                    double ox = (int)f.Seed % 7 - 3, oy = (int)(f.Seed * 10) % 3 - 1;
                    double dx = s.MouseX + ox - f.X, dy = (s.MouseY + oy - f.Y) * 2;
                    double dist = Math.Sqrt(dx * dx + dy * dy);

                    if (s.Click && dist < Sight) f.Fear = 30 + rng.Next(20);

                    if (f.Fear > 0)
                    {
                        double k = 1.6 / Math.Max(dist, 0.5);
                        tx = -dx * k; ty = -dy * k * 0.5;
                    }
                    else if (dist < Sight)
                    {
                        if (dist < BiteRange)
                        {
                            tx *= 0.1; ty *= 0.1; // hover at the cursor and nibble
                            if (f.Bite == 0) f.Bite = 8;
                        }
                        else
                        {
                            double k = (cruise + 0.35) / dist;
                            tx = dx * k; ty = dy * k * 0.5;
                        }
                    }
                }
                if (f.Fear > 0) f.Fear--;

                double ease = f.Fear > 0 ? 0.25 : 0.08;
                f.Vx += (tx - f.Vx) * ease;
                f.Vy += (ty - f.Vy) * ease;
                f.X += f.Vx;
                f.Y += f.Vy;

                // Swim off one side, come back on the other; stay inside the water vertically.
                int len = Right[f.Kind].Length;
                if (f.X < -len) f.X = g.W + len - 1;
                if (f.X > g.W + len) f.X = -len + 1;
                if (f.Y < 1) { f.Y = 1; f.Vy = Math.Abs(f.Vy); }
                if (f.Y > g.H - 2) { f.Y = g.H - 2; f.Vy = -Math.Abs(f.Vy); }

                if (rng.Next(f.Bite > 0 ? 6 : 90) == 0 && bubbles.Count < 80)
                    bubbles.Add(new Bubble { X = f.X, Y = f.Y - 1, Life = 20 + rng.Next(30) });
            }

            for (int i = bubbles.Count - 1; i >= 0; i--)
            {
                var b = bubbles[i];
                b.Y -= 0.35;
                b.X += (rng.NextDouble() - 0.5) * 0.3;
                b.Life--;
                if (b.Life <= 0 || b.Y < 0) bubbles.RemoveAt(i);
                else bubbles[i] = b;
            }
        }

        public void Draw(Grid g)
        {
            foreach (var b in bubbles)
                Put(g, (int)b.X, (int)b.Y, b.Life > 12 ? 'o' : '.', ColorBubble);

            foreach (var f in fish)
            {
                bool right = f.Vx >= 0;
                string sprite = right ? Right[f.Kind] : Left[f.Kind];
                int x0 = right ? (int)f.X - sprite.Length + 1 : (int)f.X;
                int y = (int)f.Y;
                byte color = (byte)(ColorFirst + f.Kind);
                for (int i = 0; i < sprite.Length; i++)
                {
                    char c = sprite[i];
                    // Biting: the mouth snaps open and shut.
                    bool head = right ? i == sprite.Length - 1 : i == 0;
                    if (head && f.Bite > 0 && (f.Bite / 2) % 2 == 0) c = right ? '<' : '>';
                    Put(g, x0 + i, y, c, color);
                }
                if (f.Bite > 0 && f.Bite % 4 < 2) Put(g, right ? x0 + sprite.Length : x0 - 1, y, '*', ColorBubble);
            }
        }

        static void Put(Grid g, int x, int y, char c, byte color)
        {
            if (x < 0 || y < 0 || x >= g.W || y >= g.H) return;
            int i = y * g.W + x;
            g.Chars[i] = c;
            g.Color[i] = color;
        }
    }
}
