// SPDX-License-Identifier: MIT
using SkiaSharp;

namespace Cgs3ds.Converter;

/// <summary>An RGBA image, 4 bytes per pixel, with straight (not premultiplied) alpha.</summary>
public sealed record Bitmap(int Width, int Height, byte[] Pixels)
{
    public bool IsOpaque
    {
        get
        {
            for (var i = 3; i < Pixels.Length; i += 4)
                if (Pixels[i] != 255)
                    return false;
            return true;
        }
    }

    public static Bitmap Decode(byte[] file)
    {
        using var data = SKData.CreateCopy(file);
        using var codec = SKCodec.Create(data) ?? throw new ConversionException("not a readable image");
        var info = new SKImageInfo(codec.Info.Width, codec.Info.Height, SKColorType.Rgba8888, SKAlphaType.Unpremul);
        var pixels = new byte[info.BytesSize];
        SKCodecResult result;
        unsafe
        {
            fixed (byte* p = pixels)
                result = codec.GetPixels(info, (IntPtr)p);
        }

        if (result != SKCodecResult.Success)
            throw new ConversionException($"image could not be decoded ({result})");
        return new Bitmap(info.Width, info.Height, pixels);
    }

    /// <summary>
    /// Shrinks to fit a box given by its short and long side, whichever way the image is oriented.
    /// Never enlarges, and keeps the image's own aspect ratio.
    /// </summary>
    public Bitmap Fit(int shortSide, int longSide)
    {
        var (boxWidth, boxHeight) = Width > Height ? (longSide, shortSide) : (shortSide, longSide);
        var scale = Math.Min(1.0, Math.Min((double)boxWidth / Width, (double)boxHeight / Height));
        return Resize(Math.Max(1, (int)Math.Round(Width * scale)), Math.Max(1, (int)Math.Round(Height * scale)));
    }

    /// <summary>Area-averaging downscale. Colors are weighted by alpha, so edges get no dark halo.</summary>
    private Bitmap Resize(int width, int height)
    {
        if (width == Width && height == Height)
            return this;

        // Horizontal pass into premultiplied floats, then vertical.
        var columns = Weights(Width, width);
        var rows = Weights(Height, height);
        var middle = new float[width * Height * 4];
        for (var y = 0; y < Height; y++)
        for (var x = 0; x < width; x++)
        {
            float r = 0, g = 0, b = 0, a = 0;
            foreach (var (source, weight) in columns[x])
            {
                var i = (y * Width + source) * 4;
                var alpha = Pixels[i + 3] * weight;
                r += Pixels[i] * alpha;
                g += Pixels[i + 1] * alpha;
                b += Pixels[i + 2] * alpha;
                a += alpha;
            }

            var o = (y * width + x) * 4;
            (middle[o], middle[o + 1], middle[o + 2], middle[o + 3]) = (r, g, b, a);
        }

        var output = new byte[width * height * 4];
        for (var y = 0; y < height; y++)
        for (var x = 0; x < width; x++)
        {
            float r = 0, g = 0, b = 0, a = 0;
            foreach (var (source, weight) in rows[y])
            {
                var i = (source * width + x) * 4;
                r += middle[i] * weight;
                g += middle[i + 1] * weight;
                b += middle[i + 2] * weight;
                a += middle[i + 3] * weight;
            }

            var o = (y * width + x) * 4;
            if (a > 0)
                (output[o], output[o + 1], output[o + 2]) = (ToByte(r / a), ToByte(g / a), ToByte(b / a));
            output[o + 3] = ToByte(a);
        }

        return new Bitmap(width, height, output);
    }

    private static byte ToByte(float value) => (byte)Math.Clamp((int)MathF.Round(value), 0, 255);

    private static (int Source, float Weight)[][] Weights(int from, int to)
    {
        var result = new (int, float)[to][];
        var step = (double)from / to;
        for (var i = 0; i < to; i++)
        {
            double start = i * step, end = Math.Min(from, (i + 1) * step);
            var list = new List<(int, float)>();
            for (var s = (int)start; s < from && s < end; s++)
            {
                var overlap = Math.Min(end, s + 1) - Math.Max(start, s);
                if (overlap > 1e-9)
                    list.Add((s, (float)(overlap / (end - start))));
            }

            result[i] = list.ToArray();
        }

        return result;
    }
}
