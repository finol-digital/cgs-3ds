// SPDX-License-Identifier: MIT
namespace Cgs3ds.Converter.Tests;

/// <summary>A .t3x decoded back to RGBA, without its padding.</summary>
public sealed record DecodedTexture(int Width, int Height, int TextureWidth, int TextureHeight, byte Format, byte[] Pixels)
{
    public static DecodedTexture Decode(ReadOnlySpan<byte> t3x)
    {
        Assert.Equal(1, BitConverter.ToUInt16(t3x));
        int textureWidth = 8 << (t3x[2] & 7), textureHeight = 8 << ((t3x[2] >> 3) & 7);
        int width = BitConverter.ToUInt16(t3x[5..]), height = BitConverter.ToUInt16(t3x[7..]);
        Assert.Equal(width, BitConverter.ToUInt16(t3x[13..]) * textureWidth / 1024);
        Assert.Equal(height, (1024 - BitConverter.ToUInt16(t3x[15..])) * textureHeight / 1024);

        var format = t3x[3];
        var size = format == T3x.FormatRgba8 ? 4 : 2;
        var data = Decompress(t3x[17..]);
        Assert.Equal(textureWidth * textureHeight * size, data.Length);
        var pixels = new byte[width * height * 4];
        for (var y = 0; y < height; y++)
        for (var x = 0; x < width; x++)
        {
            var z = 0;
            for (var bit = 0; bit < 3; bit++)
                z |= ((x >> bit) & 1) << (2 * bit) | ((y >> bit) & 1) << (2 * bit + 1);
            var i = ((y / 8 * (textureWidth / 8) + x / 8) * 64 + z) * size;
            var o = (y * width + x) * 4;
            if (size == 4)
            {
                (pixels[o], pixels[o + 1], pixels[o + 2], pixels[o + 3]) = (data[i + 3], data[i + 2], data[i + 1], data[i]);
                continue;
            }

            var color = data[i] | data[i + 1] << 8;
            pixels[o] = (byte)((color >> 11) * 255 / 31);
            pixels[o + 1] = (byte)((color >> 5 & 63) * 255 / 63);
            pixels[o + 2] = (byte)((color & 31) * 255 / 31);
            pixels[o + 3] = 255;
        }

        return new DecodedTexture(width, height, textureWidth, textureHeight, format, pixels);
    }

    public static byte[] Decompress(ReadOnlySpan<byte> data)
    {
        Assert.Equal(0x11, data[0]);
        var output = new byte[data[1] | data[2] << 8 | data[3] << 16];
        int i = 4, o = 0;
        while (o < output.Length)
        {
            var flags = data[i++];
            for (var bit = 7; bit >= 0 && o < output.Length; bit--)
            {
                if ((flags >> bit & 1) == 0)
                {
                    output[o++] = data[i++];
                    continue;
                }

                int length;
                switch (data[i] >> 4)
                {
                    case 0:
                        length = (data[i] << 4 | data[i + 1] >> 4) + 0x11;
                        i++;
                        break;
                    case 1:
                        length = ((data[i] & 15) << 12 | data[i + 1] << 4 | data[i + 2] >> 4) + 0x111;
                        i += 2;
                        break;
                    default:
                        length = (data[i] >> 4) + 1;
                        break;
                }

                var distance = ((data[i] & 15) << 8 | data[i + 1]) + 1;
                i += 2;
                for (; length > 0; length--, o++)
                    output[o] = output[o - distance];
            }
        }

        return output;
    }
}
