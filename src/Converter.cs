using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

namespace Glyphscape
{
    // One character and colour per cell.
    sealed class AsciiArt
    {
        public readonly int W, H;
        public readonly char[] Chars;
        public readonly uint[] Colors; // COLORREF (0x00BBGGRR)
        public readonly uint[] Glow;   // dim version of the colour, painted behind the character

        public AsciiArt(int w, int h)
        {
            W = w;
            H = h;
            Chars = new char[w * h];
            Colors = new uint[w * h];
            Glow = new uint[w * h];
        }
    }

    // Turns an image into coloured ASCII: the image is cropped to fill the screen, shrunk to one
    // pixel per cell, and each pixel's brightness picks a character while its colour tints it.
    // Colours follow ASCII Video Studio's "vivid" look: contrast is stretched to the image's own
    // range, saturation is boosted, and each colour is rescaled so thin glyphs still read bright.
    static class Converter
    {
        const string Ramp = " .:-=+*#%@";

        public static AsciiArt Convert(string path, int cols, int rows, double screenAspect)
        {
            using (var src = new Bitmap(path))
            using (var small = new Bitmap(cols, rows, PixelFormat.Format32bppRgb))
            {
                // Crop to the screen's shape ("fill"), centred.
                double srcAspect = (double)src.Width / src.Height;
                RectangleF crop = srcAspect > screenAspect
                    ? new RectangleF((float)(src.Width - src.Height * screenAspect) / 2, 0, (float)(src.Height * screenAspect), src.Height)
                    : new RectangleF(0, (float)(src.Height - src.Width / screenAspect) / 2, src.Width, (float)(src.Width / screenAspect));

                using (var g = Graphics.FromImage(small))
                {
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic; // averages properly when shrinking a lot
                    g.PixelOffsetMode = PixelOffsetMode.Half;
                    g.DrawImage(src, new Rectangle(0, 0, cols, rows), crop, GraphicsUnit.Pixel);
                }

                var data = small.LockBits(new Rectangle(0, 0, cols, rows), ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
                var px = new int[data.Stride / 4 * rows];
                Marshal.Copy(data.Scan0, px, 0, px.Length);
                small.UnlockBits(data);

                int n = cols * rows, stride = data.Stride / 4;
                var lum = new byte[n];
                var hist = new int[256];
                for (int i = 0; i < n; i++)
                {
                    int p = px[(i / cols) * stride + i % cols];
                    int l = (299 * ((p >> 16) & 0xFF) + 587 * ((p >> 8) & 0xFF) + 114 * (p & 0xFF)) / 1000;
                    lum[i] = (byte)l;
                    hist[l]++;
                }

                // Stretch brightness to the image's own range, ignoring the darkest/brightest 2%.
                int lo = 0, hi = 255, acc = 0;
                for (int t = 0; t < 256; t++)
                {
                    acc += hist[t];
                    if (acc < n * 0.02) lo = t;
                    if (acc < n * 0.98) hi = t;
                }
                double span = Math.Max(hi - lo, 1);

                var art = new AsciiArt(cols, rows);
                for (int i = 0; i < n; i++)
                {
                    int p = px[(i / cols) * stride + i % cols];
                    double r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                    double v = Math.Max(0, Math.Min(1, (lum[i] - lo) / span));
                    art.Chars[i] = Ramp[(int)(v * (Ramp.Length - 1) + 0.5)];

                    double mx = Math.Max(r, Math.Max(g, b)), mn = Math.Min(r, Math.Min(g, b)), avg = (mx + mn) / 2;
                    r = avg + (r - avg) * 1.6; g = avg + (g - avg) * 1.6; b = avg + (b - avg) * 1.6;
                    double scale = (70 + 185 * Math.Pow(v, 0.8)) / Math.Max(1, Math.Max(r, Math.Max(g, b)));
                    r *= scale; g *= scale; b *= scale;
                    art.Colors[i] = Rgb(r, g, b);

                    double glow = 0.45 * (0.5 + 0.5 * v); // stronger than the video app: a still image can afford it
                    art.Glow[i] = Rgb(r * glow, g * glow, b * glow);
                }
                return art;
            }
        }

        static uint Rgb(double r, double g, double b)
        {
            return (uint)Clamp(r) | ((uint)Clamp(g) << 8) | ((uint)Clamp(b) << 16);
        }

        static int Clamp(double v) { return v < 0 ? 0 : v > 255 ? 255 : (int)v; }
    }
}
