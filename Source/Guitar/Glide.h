#pragma once
#include "../Mixer/EffectBase.h"

namespace sf::effects
{
/** A setting for each parameter that glides to where the knob is, so nothing zips or clicks. */
template <size_t count>
struct Glide
{
    bool step (const BuiltIn& plugin, int n, double rate, std::initializer_list<size_t> switches, float& fade) noexcept
    {
        before = now;
        const float ease = 1.0f - std::exp (-(float) n / (0.02f * (float) rate));
        bool moving = false;
        for (size_t i = 0; i < count; ++i)
        {
            const float target = plugin.get ((int) i);
            if (juce::exactlyEqual (now[i], target)) continue;
            const bool stepped = std::find (switches.begin(), switches.end(), i) != switches.end();
            if (stepped) fade = 0.0f;                        // a short dip hides the switch
            now[i] = stepped || std::abs (target - now[i]) < 1.0e-3f * juce::jmax (1.0f, std::abs (target)) ? target : now[i] + (target - now[i]) * ease;
            moving = true;
        }
        return moving;
    }
    void jump (const BuiltIn& plugin) noexcept { for (size_t i = 0; i < count; ++i) now[i] = plugin.get ((int) i); before = now; }
    int choice (size_t i, int most) const noexcept { return juce::jlimit (0, most, (int) now[i]); }

    std::array<float, count> now {}, before {};
};

struct Pole
{
    float low (int c, float x) noexcept { return z[c] += k * (x - z[c]); }
    float high (int c, float x) noexcept { return x - low (c, x); }
    void set (double hz, double rate) noexcept { k = (float) (1.0 - std::exp (-2.0 * pi * hz / rate)); }
    void reset() noexcept { z[0] = z[1] = 0.0f; }
    float k = 1.0f, z[2] {};
};
} // namespace sf::effects
