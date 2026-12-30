#include "NamModel.h"
#include <NAM/get_dsp.h>
#include <NAM/activations.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace sf::guitar
{
namespace
{
constexpr double pi = 3.14159265358979323846;

double bessel (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
    return sum;
}

/** The engine trusts the sizes a file gives. This catches the ones that can't be right before it does. */
bool makesSense (const nlohmann::json& j, const std::string& key = {})
{
    if (j.is_object())
    {
        if (const auto layers = j.find ("layers"); layers != j.end() && layers->is_array())
            for (size_t i = 1; i < layers->size(); ++i)
                if (layers->at (i).value ("input_size", 1) != layers->at (i - 1).value ("channels", 1)) return false;
        for (const auto& [name, value] : j.items())
            if (name != "weights" && ! makesSense (value, name)) return false;

        if (j.value ("architecture", std::string()) == "WaveNet" && (! j.contains ("weights") || j.at ("weights").size() < 2)) return false;
        if (j.value ("architecture", std::string()) == "LSTM" && j.contains ("weights"))
        {
            const auto& c = j.at ("config");
            const size_t h = c.at ("hidden_size").get<size_t>(), layers = c.at ("num_layers").get<size_t>(), in = c.at ("input_size").get<size_t>();
            size_t needed = h + 1;
            for (size_t i = 0; i < layers; ++i) needed += 4 * h * ((i == 0 ? in : h) + h) + 6 * h;
            return in == 1 && j.at ("weights").size() == needed;
        }
        return true;
    }
    if (j.is_array())
        return std::all_of (j.begin(), j.end(), [&] (const auto& each) { return makesSense (each, key); });
    for (const char* size : { "input_size", "hidden_size", "num_layers", "channels", "bottleneck", "condition_size", "head_size", "kernel_size", "dilations", "groups" })
        if (key == size && j.is_number())
            return j.get<double>() >= 1.0 && j.get<double>() <= 1.0e6;
    return true;
}
} // namespace

void RateChanger::set (double from, double to)
{
    step = from / to;
    const double cut = std::min (1.0, to / from);
    reach = crossings / cut;
    half = (int) std::ceil (reach) + 1;
    const size_t width = (size_t) (2 * half);
    table.assign ((size_t) (phases + 1) * width, 0.0f);
    for (int p = 0; p <= phases; ++p)
    {
        float* row = table.data() + (size_t) p * width;
        double sum = 0.0;
        for (int i = 0; i < 2 * half; ++i)
        {
            const double x = (double) (i - half + 1) - (double) p / phases, a = x / reach;
            const double window = std::abs (a) < 1.0 ? bessel (9.0 * std::sqrt (1.0 - a * a)) / bessel (9.0) : 0.0;
            const double sinc = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (pi * x * cut) / (pi * x * cut);
            row[i] = (float) (window * sinc);
            sum += row[i];
        }
        for (int i = 0; i < 2 * half; ++i) row[i] = (float) (row[i] / sum);
    }
    ring.assign (2 * ringSize, 0.0f);
    reset();
}

void RateChanger::reset() noexcept
{
    std::fill (ring.begin(), ring.end(), 0.0f);
    received = made = 0;
}

int RateChanger::process (const float* in, int n, float* out) noexcept
{
    for (int i = 0; i < n; ++i, ++received)
    {
        const auto at = (size_t) (received & (ringSize - 1));
        ring[at] = ring[at + ringSize] = in[i];
    }
    int count = 0;
    const int width = 2 * half;
    for (;; ++made, ++count)
    {
        const double time = (double) made * step;
        const auto whole = (long long) time;
        if (whole + half >= received) return count;
        const double p = (time - (double) whole) * phases;
        const int row = (int) p;
        const float along = (float) (p - row);
        const float* a = table.data() + (size_t) row * (size_t) width;
        const float* b = a + width;
        const float* x = ring.data() + (size_t) ((whole - half + 1) & (ringSize - 1));
        float sum = 0.0f;
        for (int i = 0; i < width; ++i) sum += x[i] * (a[i] + along * (b[i] - a[i]));
        out[count] = sum;
    }
}

//==============================================================================
NamModel::NamModel() = default;
NamModel::~NamModel() = default;

std::unique_ptr<NamModel> NamModel::create (const std::string& text, std::string& error)
{
    try
    {
        [[maybe_unused]] static const bool once = [] { nam::activations::Activation::enable_fast_tanh(); return true; }();
        const auto json = nlohmann::json::parse (text);
        if (! json.is_object() || ! json.contains ("architecture") || ! json.contains ("weights"))
        {
            error = "isn't a Neural Amp Modeler file.";
            return {};
        }
        if (! makesSense (json))
            throw std::runtime_error ("sizes");
        std::unique_ptr<NamModel> m (new NamModel());
        nam::DspLoadOptions options;
        options.prewarm = false;
        m->network = nam::get_dsp (json, options);
        if (m->network == nullptr || m->network->NumInputChannels() != 1 || m->network->NumOutputChannels() != 1)
        {
            error = "has more than one input or output, which 581 can't use.";
            return {};
        }
        if (const double r = m->network->GetExpectedSampleRate(); r > 0.0)
            m->modelRate = r;
        if (! (m->modelRate >= 8000.0 && m->modelRate <= 400000.0))
        {
            error = "has an impossible sample rate.";
            return {};
        }
        if (const auto info = json.find ("metadata"); info != json.end() && info->is_object())
        {
            const auto word = [&] (const char* key) { const auto i = info->find (key); return i != info->end() && i->is_string() ? i->get<std::string>() : std::string(); };
            m->name = word ("name");
            m->cabinet = word ("gear_type").find ("cab") != std::string::npos;
        }

        // Play it something like a guitar: this shows whether it works at all, and how loud it is.
        m->network->SetPrewarmOnReset (true);
        m->network->Reset (m->modelRate, block);
        std::vector<float> in ((size_t) block), out ((size_t) block);
        double sum = 0.0;
        const int blocks = (int) (m->modelRate * 0.4) / block;
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < block; ++i)
            {
                const double t = (b * block + i) / m->modelRate, note = std::fmod (t, 0.2);
                in[(size_t) i] = (float) (0.25 * std::exp (-6.0 * note) * (std::sin (2 * pi * 110 * t) + 0.6 * std::sin (2 * pi * 220 * t) + 0.4 * std::sin (2 * pi * 330 * t) + 0.2 * std::sin (2 * pi * 660 * t)));
            }
            m->run (in.data(), out.data(), block);
            for (float v : out)
            {
                if (! std::isfinite (v)) { error = "is damaged: it doesn't give a usable sound."; return {}; }
                sum += (double) v * v;
            }
        }
        const double measured = 10.0 * std::log10 (std::max (1.0e-12, sum / (blocks * block)));
        const double loudness = m->network->HasLoudness() ? m->network->GetLoudness() : measured;
        m->level = (float) std::pow (10.0, std::clamp (-18.0 - loudness, -40.0, 40.0) / 20.0);
        return m;
    }
    catch (const std::exception&)
    {
        error = "can't be read. It's damaged, or from a newer NAM.";
        return {};
    }
}

void NamModel::prepare (double sessionRate)
{
    const bool adapts = network->SupportsArbitrarySampleRate();
    converting = ! adapts && std::abs (sessionRate - modelRate) > 0.5;
    network->Reset (adapts ? sessionRate : modelRate, block);
    scratch.assign (most, 0.0f);
    answer.assign (most, 0.0f);
    delay = 0;
    finished = sent = 0;
    if (converting)
    {
        up.set (sessionRate, modelRate);
        down.set (modelRate, sessionRate);
        delay = (int) std::ceil (up.getReach() + down.getReach() * sessionRate / modelRate + 2.0 * (1.0 + sessionRate / modelRate)) + 2;
        waiting.assign (4096, 0.0f);
    }
}

void NamModel::run (float* in, float* out, int n) noexcept
{
    for (int at = 0; at < n; at += block)
    {
        float* i = in + at;
        float* o = out + at;
        network->process (&i, &o, std::min (block, n - at));
    }
}

void NamModel::process (const float* in, float* out, int n) noexcept
{
    // Nothing that could stay inside the network for ever is let in.
    const auto safe = [] (float x) { return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f; };
    float piece[block];
    for (int at = 0; at < n;)
    {
        // Small enough that a big change of rate still fits
        const int now = std::min (converting ? 64 : block, n - at);
        for (int i = 0; i < now; ++i) piece[i] = safe (in[at + i]);
        if (! converting)
        {
            run (piece, out + at, now);
        }
        else
        {
            const int inside = up.process (piece, now, scratch.data());
            run (scratch.data(), answer.data(), inside);
            const int back = down.process (answer.data(), inside, scratch.data());
            for (int i = 0; i < back; ++i, ++finished) waiting[(size_t) (finished & 4095)] = scratch[(size_t) i];
            for (int i = 0; i < now; ++i, ++sent)
            {
                const long long want = sent - delay;
                out[at + i] = want >= 0 && want < finished ? waiting[(size_t) (want & 4095)] : 0.0f;
            }
        }
        for (int i = 0; i < now; ++i) out[at + i] *= level;
        at += now;
    }
}
} // namespace sf::guitar
