using System;

namespace Glyphscape
{
    // Seeded 3D value noise. Time is one of the axes and only moves forward,
    // so the patterns never come back to a previous state.
    sealed class Noise
    {
        readonly int seed;

        public Noise(int seed)
        {
            this.seed = seed;
        }

        float Hash(int x, int y, int z)
        {
            unchecked
            {
                int h = seed + x * 374761393 + y * 668265263 + z * 1274126177;
                h = (h ^ (h >> 13)) * 1274126177;
                return ((h ^ (h >> 16)) & 0xFFFFFF) / 16777215f;
            }
        }

        public double Get(double x, double y, double z)
        {
            double fx = Math.Floor(x), fy = Math.Floor(y), fz = Math.Floor(z);
            int xi = (int)fx, yi = (int)fy, zi = (int)fz;
            double u = Fade(x - fx), v = Fade(y - fy), w = Fade(z - fz);

            double a = Lerp(Hash(xi, yi, zi), Hash(xi + 1, yi, zi), u);
            double b = Lerp(Hash(xi, yi + 1, zi), Hash(xi + 1, yi + 1, zi), u);
            double c = Lerp(Hash(xi, yi, zi + 1), Hash(xi + 1, yi, zi + 1), u);
            double d = Lerp(Hash(xi, yi + 1, zi + 1), Hash(xi + 1, yi + 1, zi + 1), u);
            return Lerp(Lerp(a, b, v), Lerp(c, d, v), w);
        }

        // Fractal sum of octaves, normalised to roughly 0..1.
        public double Fbm(double x, double y, double z, int octaves)
        {
            double sum = 0, amp = 1, total = 0;
            for (int i = 0; i < octaves; i++)
            {
                sum += Get(x, y, z) * amp;
                total += amp;
                x *= 2; y *= 2; z *= 2;
                amp *= 0.5;
            }
            return sum / total;
        }

        static double Fade(double t) { return t * t * (3 - 2 * t); }
        static double Lerp(double a, double b, double t) { return a + (b - a) * t; }
    }
}
