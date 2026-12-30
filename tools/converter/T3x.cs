// SPDX-License-Identifier: MIT
using System.Buffers.Binary;
using System.Numerics;

namespace Cgs3ds.Converter;

/// <summary>
/// Encodes an image as a .t3x texture, loadable with citro3d's Tex3DS_TextureImport. Opaque images
/// become RGB565; images with transparency become RGBA8, which keeps rounded corners smooth.
/// </summary>
public static class T3x
{
    public const byte FormatRgba8 = 0;
    public const byte FormatRgb565 = 3;

    public static byte[] Encode(Bitmap image)
    {
        var width = TextureSize(image.Width);
        var height = TextureSize(image.Height);
        var format = image.IsOpaque ? FormatRgb565 : FormatRgba8;

        var header = new byte[17];
        BinaryPrimitives.WriteUInt16LittleEndian(header, 1); // sub-texture count
        header[2] = (byte)((BitOperations.Log2((uint)width) - 3) | ((BitOperations.Log2((uint)height) - 3) << 3));
        header[3] = format;
        // The sub-texture's edges are in 1/1024ths, with the vertical origin at the bottom.
        ReadOnlySpan<int> sub =
        [
            image.Width, image.Height, 0, 1024, image.Width * 1024 / width, 1024 - image.Height * 1024 / height
        ];
        for (var i = 0; i < sub.Length; i++)
            BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(5 + i * 2), (ushort)sub[i]);

        return [.. header, .. Lz11.Compress(Tile(image, width, height, format))];
    }

    private static int TextureSize(int size)
    {
        if (size > 1024)
            throw new ArgumentException("Textures are at most 1024 pixels wide and high");
        return (int)Math.Max(8, BitOperations.RoundUpToPowerOf2((uint)size));
    }

    /// <summary>
    /// The GPU stores 8x8 tiles, with the pixels inside each in Z-order. Space beyond the image
    /// repeats its last row and column, so filtering at the edge does not blend in black.
    /// </summary>
    private static byte[] Tile(Bitmap image, int width, int height, byte format)
    {
        var bytesPerPixel = format == FormatRgba8 ? 4 : 2;
        var output = new byte[width * height * bytesPerPixel];
        var pixels = BleedColor(image);
        var o = 0;
        for (var tileY = 0; tileY < height; tileY += 8)
        for (var tileX = 0; tileX < width; tileX += 8)
        for (var i = 0; i < 64; i++)
        {
            var x = Math.Min(image.Width - 1, tileX + ((i & 1) | ((i >> 1) & 2) | ((i >> 2) & 4)));
            var y = Math.Min(image.Height - 1, tileY + (((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4)));
            var p = (y * image.Width + x) * 4;
            if (format == FormatRgba8)
            {
                output[o] = pixels[p + 3];
                output[o + 1] = pixels[p + 2];
                output[o + 2] = pixels[p + 1];
                output[o + 3] = pixels[p];
            }
            else
            {
                var color = (Scale(pixels[p], 31) << 11) | (Scale(pixels[p + 1], 63) << 5) | Scale(pixels[p + 2], 31);
                BinaryPrimitives.WriteUInt16LittleEndian(output.AsSpan(o), (ushort)color);
            }

            o += bytesPerPixel;
        }

        return output;
    }

    private static int Scale(byte value, int max) => (value * max + 127) / 255;

    /// <summary>
    /// Gives each fully transparent pixel the color of a visible neighbor. Its own color is
    /// invisible, but filtering would otherwise mix it into the card's edge.
    /// </summary>
    private static byte[] BleedColor(Bitmap image)
    {
        if (image.IsOpaque)
            return image.Pixels;

        var source = image.Pixels;
        var output = (byte[])source.Clone();
        for (var y = 0; y < image.Height; y++)
        for (var x = 0; x < image.Width; x++)
        {
            var o = (y * image.Width + x) * 4;
            if (source[o + 3] != 0)
                continue;
            int r = 0, g = 0, b = 0, count = 0;
            for (var ny = Math.Max(0, y - 1); ny <= Math.Min(image.Height - 1, y + 1); ny++)
            for (var nx = Math.Max(0, x - 1); nx <= Math.Min(image.Width - 1, x + 1); nx++)
            {
                var n = (ny * image.Width + nx) * 4;
                if (source[n + 3] == 0)
                    continue;
                r += source[n];
                g += source[n + 1];
                b += source[n + 2];
                count++;
            }

            // Pixels with no visible neighbor become plain black, which compresses best.
            for (var c = 0; c < 3; c++)
                output[o + c] = count == 0 ? (byte)0 : (byte)((c == 0 ? r : c == 1 ? g : b) / count);
        }

        return output;
    }
}
