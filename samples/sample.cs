#region Shapes and it's fine
using System;
namespace Demo;

/* A block
   comment */
public sealed record Circle(double Radius) : IShape
{
    private const int MAX_SIZE = 1_000;
    public string Path => @"C:\temp\""x""";
    public string Json => """
        { "radius": 1 }
        """;
    public override string ToString() => $"{Radius:F2} cm"; // note
}
#endregion
