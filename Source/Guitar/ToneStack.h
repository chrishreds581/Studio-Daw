#pragma once
#include <cmath>

namespace sf::guitar
{
/** The passive treble, middle and bass network found in most valve amps, worked out from its component values. The three
    controls share parts, so each changes what the others do, which is why these amps respond the way they do. */
struct ToneStack
{
    struct Parts { double r1, r2, r3, r4, c1, c2, c3; };
    static constexpr Parts american { 250e3, 1e6, 25e3, 56e3, 250e-12, 20e-9, 20e-9 };
    static constexpr Parts british  { 220e3, 1e6, 25e3, 33e3, 470e-12, 22e-9, 22e-9 };

    /** Controls from 0 to 1. */
    void set (const Parts& p, double bass, double middle, double treble, double rate) noexcept
    {
        const double l = std::exp ((bass - 1.0) * 3.4), m = middle, t = treble;          // the bass control has a logarithmic track
        const auto [R1, R2, R3, R4, C1, C2, C3] = p;
        const double C = C1 * C2 * C3, R33 = R3 * R3;
        const double n1 = t * C1 * R1 + m * C3 * R3 + l * (C1 * R2 + C2 * R2) + (C1 * R3 + C2 * R3);
        const double n2 = t * (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4) - m * m * (C1 * C3 * R33 + C2 * C3 * R33) + m * (C1 * C3 * R1 * R3 + C1 * C3 * R33 + C2 * C3 * R33)
                        + l * (C1 * C2 * R1 * R2 + C1 * C2 * R2 * R4 + C1 * C3 * R2 * R4) + l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3)
                        + (C1 * C2 * R1 * R3 + C1 * C2 * R3 * R4 + C1 * C3 * R3 * R4);
        const double n3 = C * (l * m * (R1 * R2 * R3 + R2 * R3 * R4) + (m - m * m) * (R1 * R33 + R33 * R4) + t * R1 * R3 * R4 - t * m * R1 * R3 * R4 + t * l * R1 * R2 * R4);
        const double d1 = (C1 * R1 + C1 * R3 + C2 * R3 + C2 * R4 + C3 * R4) + m * C3 * R3 + l * (C1 * R2 + C2 * R2);
        const double d2 = m * (C1 * C3 * R1 * R3 - C2 * C3 * R3 * R4 + C1 * C3 * R33 + C2 * C3 * R33) + l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3) - m * m * (C1 * C3 * R33 + C2 * C3 * R33)
                        + l * (C1 * C2 * R2 * R4 + C1 * C2 * R1 * R2 + C1 * C3 * R2 * R4 + C2 * C3 * R2 * R4)
                        + (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4 + C1 * C2 * R3 * R4 + C1 * C2 * R1 * R3 + C1 * C3 * R3 * R4 + C2 * C3 * R3 * R4);
        const double d3 = C * (l * m * (R1 * R2 * R3 + R2 * R3 * R4) - m * m * (R1 * R33 + R33 * R4) + m * (R33 * R4 + R1 * R33 - R1 * R3 * R4) + l * R1 * R2 * R4 + R1 * R3 * R4);

        // Bilinear transform. Run well above the audio band, so its squashing of the top doesn't show.
        const double k = 2.0 * rate, k2 = k * k, k3 = k2 * k;
        const double a0 = 1 + d1 * k + d2 * k2 + d3 * k3;
        b[0] = (n1 * k + n2 * k2 + n3 * k3) / a0;
        b[1] = (n1 * k - n2 * k2 - 3 * n3 * k3) / a0;
        b[2] = (-n1 * k - n2 * k2 + 3 * n3 * k3) / a0;
        b[3] = (-n1 * k + n2 * k2 - n3 * k3) / a0;
        a[0] = (3 + d1 * k - d2 * k2 - 3 * d3 * k3) / a0;
        a[1] = (3 - d1 * k - d2 * k2 + 3 * d3 * k3) / a0;
        a[2] = (1 - d1 * k + d2 * k2 - d3 * k3) / a0;
    }

    double process (int channel, double x) noexcept
    {
        auto& s = z[channel];
        const double y = b[0] * x + s[0];
        s[0] = b[1] * x - a[0] * y + s[1];
        s[1] = b[2] * x - a[1] * y + s[2];
        s[2] = b[3] * x - a[2] * y;
        return y;
    }
    void reset() noexcept { for (auto& c : z) for (auto& v : c) v = 0.0; }

    double b[4] {}, a[3] {}, z[2][3] {};
};
} // namespace sf::guitar
