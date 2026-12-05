using System;

namespace Glyphscape
{
    // The character screen effects draw into. Color 0 means "empty" and is never drawn.
    sealed class Grid
    {
        public readonly int W, H;
        public readonly char[] Chars;
        public readonly byte[] Color;

        public Grid(int w, int h)
        {
            W = w;
            H = h;
            Chars = new char[w * h];
            Color = new byte[w * h];
        }

        public static uint Rgb(int r, int g, int b)
        {
            return (uint)(r | (g << 8) | (b << 16));
        }
    }

    // An animated wallpaper mode. Palettes have 8 entries; entry 0 is unused (background).
    interface IEffect
    {
        string Name { get; }
        uint[] Palette { get; }
        void Reset(Grid g, Random rng);
        void Step(Grid g, double t, Signals s);
    }
}
