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

        public AsciiArt(int w, int h)
        {
            W = w;
            H = h;
            Chars = new char[w * h];
            Colors = new uint[w * h];
        }
    }

    // Turns an image into coloured ASCII: the image is cropped to fill the screen, shrunk to one
    // pixel per cell, and each pixel's brightness picks a character while its colour tints it.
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

                var art = new AsciiArt(cols, rows);
                for (int y = 0; y < rows; y++)
                {
                    for (int x = 0; x < cols; x++)
                    {
                        int p = px[y * (data.Stride / 4) + x];
                        int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                        double lum = (0.299 * r + 0.587 * g + 0.114 * b) / 255;
                        int i = y * cols + x;
                        art.Chars[i] = Ramp[(int)(lum * (Ramp.Length - 1) + 0.5)];

                        // A glyph covers only part of its cell, so lift the colour to keep the image bright.
                        int max = Math.Max(r, Math.Max(g, b));
                        double boost = max == 0 ? 1 : Math.Min(1.6, 255.0 / max);
                        art.Colors[i] = (uint)(Math.Min(255, (int)(r * boost))
                            | (Math.Min(255, (int)(g * boost)) << 8)
                            | (Math.Min(255, (int)(b * boost)) << 16));
                    }
                }
                return art;
            }
        }
    }
}
