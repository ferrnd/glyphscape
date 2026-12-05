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
    // pixel per cell, and each pixel's brightness picks a character.
    // Colours are faithful: a cell is seen as the mix of its character and its background, weighted
    // by how much of the cell the glyph covers, so both colours are solved for that mix to equal the
    // original pixel exactly. The glyph is a brighter shade of the colour, the background a darker one.
    static class Converter
    {
        // Character sets, darkest first (same presets as ASCII Video Studio).
        public static readonly string[] SetNames = { "Classic", "Binary 01", "Blocks", "Dense" };
        public static readonly string[] Sets =
        {
            " .:-=+*xoX#%@",
            " 01",
            " ░▒▓█",
            " .'`^\",:;Il!i><~+_-?][}{1)(|\\/tfjrxnuvczXYUJCLQ0OZmwqpdbkhao*#MW&8%B@$",
        };

        const double Contrast = 0.6; // how much darker the background is than the glyph, before balancing

        // coverage[i]: fraction (0..1) of a cell covered by ramp[i] in the font used to draw it.
        public static AsciiArt Convert(string path, int cols, int rows, double screenAspect, string ramp, double[] coverage, bool glow)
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
                    int k = (int)(v * (ramp.Length - 1) + 0.5);
                    art.Chars[i] = ramp[k];
                    double c = coverage[k], max = Math.Max(r, Math.Max(g, b));

                    if (!glow)
                    {
                        // No background to balance with: brighten the glyph as far as the colour allows.
                        double up = c > 0 && max > 0 ? Math.Min(1 / c, 255 / max) : 1;
                        art.Colors[i] = Rgb(r * up, g * up, b * up);
                        continue;
                    }

                    // Glyph = colour * f, background = colour * q, with c*f + (1-c)*q = 1 (same hue, exact mix).
                    double f = c > 0 ? Math.Min((1 - Contrast * (1 - c)) / c, 3) : 1;
                    if (max > 0) f = Math.Min(f, 255 / max);
                    double q = c < 1 ? Math.Max(0, (1 - c * f) / (1 - c)) : 0;
                    art.Colors[i] = Rgb(r * f, g * f, b * f);
                    art.Glow[i] = Rgb(r * q, g * q, b * q);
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
