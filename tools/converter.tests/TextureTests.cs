// SPDX-License-Identifier: MIT
namespace Cgs3ds.Converter.Tests;

public class TextureTests
{
    public static TheoryData<int, int> Lz11Inputs => new()
    {
        { 0, 256 }, { 1, 256 }, { 2, 1 }, { 3, 1 }, { 17, 1 }, { 18, 1 }, { 273, 1 }, { 274, 1 },
        { 70000, 1 }, { 5000, 2 }, { 20000, 256 }
    };

    [Theory]
    [MemberData(nameof(Lz11Inputs))]
    public void Lz11RoundTrips(int length, int distinctValues)
    {
        var random = new Random(1);
        var data = Enumerable.Range(0, length).Select(_ => (byte)random.Next(distinctValues)).ToArray();
        Assert.Equal(data, DecodedTexture.Decompress(Lz11.Compress(data)));
    }

    [Fact]
    public void TransparentImagesKeepEveryBit()
    {
        var random = new Random(1);
        var pixels = new byte[60 * 90 * 4];
        random.NextBytes(pixels);
        for (var i = 3; i < pixels.Length; i += 4)
            pixels[i] = (byte)Math.Max(1, (int)pixels[i]);
        var texture = DecodedTexture.Decode(T3x.Encode(new Bitmap(60, 90, pixels)));
        Assert.Equal((60, 90, 64, 128, T3x.FormatRgba8),
            (texture.Width, texture.Height, texture.TextureWidth, texture.TextureHeight, texture.Format));
        Assert.Equal(pixels, texture.Pixels);
    }

    [Fact]
    public void OpaqueImagesUseHalfTheMemory()
    {
        byte[] pixels = [255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255];
        var texture = DecodedTexture.Decode(T3x.Encode(new Bitmap(2, 2, pixels)));
        Assert.Equal(T3x.FormatRgb565, texture.Format);
        Assert.Equal(pixels, texture.Pixels);
    }

    [Theory]
    [InlineData(500, 726, 64, 93)]
    [InlineData(1024, 512, 128, 64)]
    [InlineData(30, 40, 30, 40)]
    public void FitKeepsAspectAndNeverEnlarges(int width, int height, int expectedWidth, int expectedHeight)
    {
        var image = new Bitmap(width, height, new byte[width * height * 4]).Fit(64, 128);
        Assert.Equal((expectedWidth, expectedHeight), (image.Width, image.Height));
    }

    [Fact]
    public void TransparentPixelsDoNotTintTheirNeighbors()
    {
        // White next to invisible red, averaged into one pixel, must stay white.
        var pixels = Enumerable.Range(0, 128 * 128)
            .SelectMany(i => i % 2 == 0 ? new byte[] { 255, 255, 255, 255 } : [255, 0, 0, 0]).ToArray();
        var small = new Bitmap(128, 128, pixels).Fit(64, 64);
        Assert.Equal(new byte[] { 255, 255, 255, 128 }, small.Pixels[..4]);
    }
}
