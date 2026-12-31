#include "import/WavToSample.h"

#include <vt/Constants.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>

namespace wavsample {

namespace {

uint32_t U32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

struct Pitch {
    double frequency = 0;     // 0: none found
    double aperiodicity = 1;  // YIN's d' at the period: 0 a pure tone, ~1 noise
};

// YIN (de Cheveigné and Kawahara, 2002) over `w` samples from `x`, for
// periods between minTau and maxTau samples.
Pitch Yin(const float* x, int w, int minTau, int maxTau, int rate)
{
    Pitch p;
    if (maxTau <= minTau + 2)
        return p;
    std::vector<double> d(static_cast<size_t>(maxTau) + 2, 0.0);
    for (int tau = 1; tau <= maxTau + 1; tau++) {
        double s = 0;
        for (int j = 0; j < w; j++) {
            const double diff = static_cast<double>(x[j]) - x[j + tau];
            s += diff * diff;
        }
        d[static_cast<size_t>(tau)] = s;
    }
    // the cumulative mean normalised difference
    std::vector<double> dn(d.size(), 1.0);
    double sum = 0;
    for (int tau = 1; tau <= maxTau + 1; tau++) {
        sum += d[static_cast<size_t>(tau)];
        dn[static_cast<size_t>(tau)] = sum > 0 ? d[static_cast<size_t>(tau)] * tau / sum : 1.0;
    }
    int best = -1;
    for (int tau = minTau; tau <= maxTau; tau++)
        if (dn[static_cast<size_t>(tau)] < 0.15) {
            while (tau + 1 <= maxTau && dn[static_cast<size_t>(tau + 1)] < dn[static_cast<size_t>(tau)])
                tau++;
            best = tau;
            break;
        }
    if (best < 0) {
        best = minTau;
        for (int tau = minTau; tau <= maxTau; tau++)
            if (dn[static_cast<size_t>(tau)] < dn[static_cast<size_t>(best)])
                best = tau;
    }
    // between samples: the parabola through the minimum and its neighbours
    double t = best;
    if (best > 1 && best < maxTau + 1) {
        const double a = dn[static_cast<size_t>(best - 1)], b = dn[static_cast<size_t>(best)],
                     c = dn[static_cast<size_t>(best + 1)];
        const double den = a - 2 * b + c;
        if (den > 0)
            t += 0.5 * (a - c) / den;
    }
    p.aperiodicity = dn[static_cast<size_t>(best)];
    p.frequency = t > 0 ? rate / t : 0;
    return p;
}

double Period(double frequency, int chipFreq) { return chipFreq / 16.0 / frequency; }

}  // namespace

double NoteFrequency(int note) { return 440.0 * std::pow(2.0, (note - 45) / 12.0); }

bool ReadWav(const std::string& path, Audio& audio, std::string& error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "Could not open " + path;
        return false;
    }
    const std::vector<uint8_t> f((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (f.size() < 12 || std::memcmp(f.data(), "RIFF", 4) != 0 || std::memcmp(f.data() + 8, "WAVE", 4) != 0) {
        error = "Not a WAV file.";
        return false;
    }
    int format = 0, channels = 0, bits = 0;
    const uint8_t* data = nullptr;
    size_t dataSize = 0;
    for (size_t pos = 12; pos + 8 <= f.size();) {
        const uint32_t len = U32(&f[pos + 4]);
        const size_t body = pos + 8;
        const size_t have = std::min<size_t>(len, f.size() - body);
        if (std::memcmp(&f[pos], "fmt ", 4) == 0 && have >= 16) {
            format = U16(&f[body]);
            channels = U16(&f[body + 2]);
            audio.rate = static_cast<int>(U32(&f[body + 4]));
            bits = U16(&f[body + 14]);
            if (format == 0xFFFE && have >= 26)  // WAVE_FORMAT_EXTENSIBLE: the sub-format's first word
                format = U16(&f[body + 24]);
        } else if (std::memcmp(&f[pos], "data", 4) == 0) {
            data = &f[body];
            dataSize = have;
        }
        pos = body + len + (len & 1);
    }
    if (!data || channels < 1 || audio.rate < 8000 || !(format == 1 || format == 3)) {
        error = "Unsupported WAV (PCM or float only).";
        return false;
    }
    const int bytes = bits / 8;
    if (!(format == 1 ? (bits == 8 || bits == 16 || bits == 24 || bits == 32) : bits == 32)) {
        error = "Unsupported WAV sample size.";
        return false;
    }
    const size_t frames = dataSize / (static_cast<size_t>(bytes) * channels);
    audio.mono.assign(frames, 0.0f);
    for (size_t i = 0; i < frames; i++) {
        double s = 0;
        for (int c = 0; c < channels; c++) {
            const uint8_t* p = data + (i * channels + c) * bytes;
            double v;
            if (format == 3) {
                float fl;
                std::memcpy(&fl, p, 4);
                v = fl;
            } else if (bits == 8) {
                v = (p[0] - 128) / 128.0;
            } else if (bits == 16) {
                v = static_cast<int16_t>(U16(p)) / 32768.0;
            } else if (bits == 24) {
                int32_t x = p[0] | (p[1] << 8) | (p[2] << 16);
                if (x & 0x800000)
                    x |= ~0xFFFFFF;
                v = x / 8388608.0;
            } else {
                v = static_cast<int32_t>(U32(p)) / 2147483648.0;
            }
            s += v;
        }
        audio.mono[i] = static_cast<float>(s / channels);
    }
    return true;
}

bool Convert(const Audio& audio, const Options& o, Result& result, std::string& error)
{
    result = Result{};
    const std::vector<float>& x = audio.mono;
    float peak = 0;
    for (float v : x)
        peak = std::max(peak, std::abs(v));
    if (peak <= 1e-5f) {
        error = "The recording is silent.";
        return false;
    }
    // from where the sound starts (40 dB under its peak)
    size_t start = 0;
    while (start < x.size() && std::abs(x[start]) < peak * 0.01f)
        start++;
    const double tickLen = audio.rate / o.intHz;
    const int ticks = std::clamp(static_cast<int>((x.size() - start) / tickLen), 1, std::clamp(o.maxTicks, 1, vt::MaxSampleLength));

    // a tick's loudness, pitch and brightness
    const int window = std::max(static_cast<int>(tickLen), 512);
    const int minTau = std::max(2, audio.rate / 4000);
    int maxTau = audio.rate / 30;
    if (o.note >= 0)  // within an octave and a half of the note: no octave mistakes
        maxTau = std::min(maxTau, static_cast<int>(audio.rate / (NoteFrequency(o.note) / 2.5)));
    struct Tick {
        double rms = 0;
        Pitch pitch;
        double brightness = 0;  // Hz, from zero crossings
    };
    std::vector<Tick> t(static_cast<size_t>(ticks));
    double maxRms = 0;
    for (int i = 0; i < ticks; i++) {
        const size_t a = start + static_cast<size_t>(i * tickLen);
        const size_t b = std::min(x.size(), start + static_cast<size_t>((i + 1) * tickLen));
        double s = 0;
        int crossings = 0;
        for (size_t j = a; j < b; j++) {
            s += static_cast<double>(x[j]) * x[j];
            if (j > a && (x[j] >= 0) != (x[j - 1] >= 0))
                crossings++;
        }
        Tick& k = t[static_cast<size_t>(i)];
        k.rms = b > a ? std::sqrt(s / (b - a)) : 0;
        k.brightness = b > a ? crossings * audio.rate / (2.0 * (b - a)) : 0;
        maxRms = std::max(maxRms, k.rms);
        if (a + window + maxTau + 2 <= x.size())
            k.pitch = Yin(&x[a], window, minTau, maxTau, audio.rate);
    }

    // drums: each tick's reading the median of it and its neighbours (a
    // drum's pitch is hard to read; single wrong readings sound as clicks)
    if (o.drum && ticks >= 3) {
        std::vector<Pitch> raw(static_cast<size_t>(ticks));
        for (int i = 0; i < ticks; i++)
            raw[static_cast<size_t>(i)] = t[static_cast<size_t>(i)].pitch;
        auto median3 = [](double a, double b, double c) { return std::max(std::min(a, b), std::min(std::max(a, b), c)); };
        for (int i = 1; i + 1 < ticks; i++) {
            const Pitch &a = raw[static_cast<size_t>(i - 1)], &b = raw[static_cast<size_t>(i)], &c = raw[static_cast<size_t>(i + 1)];
            t[static_cast<size_t>(i)].pitch.aperiodicity = median3(a.aperiodicity, b.aperiodicity, c.aperiodicity);
            if (a.frequency > 0 && b.frequency > 0 && c.frequency > 0)
                t[static_cast<size_t>(i)].pitch.frequency = median3(a.frequency, b.frequency, c.frequency);
        }
    }

    // the reference note: as given, else the tonal ticks' median pitch
    std::vector<double> heard;
    for (const Tick& k : t)
        if (k.pitch.frequency > 0 && k.pitch.aperiodicity < 0.3 && k.rms > maxRms * 0.05)
            heard.push_back(k.pitch.frequency);
    if (!heard.empty()) {
        std::nth_element(heard.begin(), heard.begin() + heard.size() / 2, heard.end());
        result.frequency = heard[heard.size() / 2];
    }
    if (o.note >= 0)
        result.note = o.note;
    else if (result.frequency > 0)
        result.note = std::clamp(static_cast<int>(std::lround(45 + 12 * std::log2(result.frequency / 440.0))), 0, vt::NoteCount - 1);
    else
        result.note = 48;  // noise only: C-5
    // the offsets count from the recording's own pitch when it is near the
    // note (a SoundFont's piano a few cents sharp shouldn't play sharp)
    double refPeriod = Period(NoteFrequency(result.note), o.chipFreq);
    if (!o.drum && result.frequency > 0 && std::abs(1200 * std::log2(result.frequency / NoteFrequency(result.note))) < 100)
        refPeriod = Period(result.frequency, o.chipFreq);

    vt::Sample& smp = result.sample;
    smp = vt::Sample{};
    int lastHeard = 0;
    for (int i = 0; i < ticks; i++) {
        const Tick& k = t[static_cast<size_t>(i)];
        vt::SampleTick& s = smp.Ticks[static_cast<size_t>(i)];
        const double db = k.rms > 0 ? 20 * std::log10(k.rms / maxRms) : -100;
        s.Amplitude = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(15 + db / 3)), 0, 15));
        const double ap = k.pitch.frequency > 0 ? k.pitch.aperiodicity : 1.0;
        bool tone, noise;
        if (o.drum) {
            tone = ap < 0.35;
            noise = ap > 0.25;
        } else {
            tone = true;
            noise = ap > 0.6 && i < 3;  // a breathy or struck attack
        }
        s.Mixer_Ton = tone;
        s.Mixer_Noise = noise;
        if (tone && k.pitch.frequency > 0 && ap < 0.5) {
            const double cents = 1200 * std::log2(Period(k.pitch.frequency, o.chipFreq) > 0 ? refPeriod / Period(k.pitch.frequency, o.chipFreq) : 1);
            // a melodic note's offsets: its vibrato and slides (an octave
            // out is a detection mistake); a drum's: its whole sweep
            if (o.drum || std::abs(cents) < 700)
                s.AddToTone = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(Period(k.pitch.frequency, o.chipFreq) - refPeriod)), -0xFFF, 0xFFF));
        } else if (i > 0) {
            s.AddToTone = smp.Ticks[static_cast<size_t>(i - 1)].AddToTone;
        }
        if (noise) {
            // AY noise of period N reaches about chip / (32 N): its middle there
            const double n = k.brightness > 0 ? o.chipFreq / (64.0 * k.brightness) : 15;
            s.Add_to_Envelope_or_Noise = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(n)), 0, 15));
        }
        if (s.Amplitude > 0)
            lastHeard = i;
    }
    // melodic notes: no small offsets between detections (steadier tuning)
    if (!o.drum)
        for (int i = 0; i < ticks; i++) {
            int16_t& v = smp.Ticks[static_cast<size_t>(i)].AddToTone;
            if (std::abs(v) <= 1)
                v = 0;
        }

    // the length: to the last tick heard, then silence; a sound still going
    // at the end loops its last steady stretch (volume within a level)
    int length = lastHeard + 1;
    int loop;
    if (length < ticks) {
        smp.Ticks[static_cast<size_t>(length)] = vt::SampleTick{};
        length++;
        loop = length - 1;
    } else {
        loop = length - 1;
        const int last = smp.Ticks[static_cast<size_t>(length - 1)].Amplitude;
        for (int i = length - 1; i >= std::max(0, length - 24); i--) {
            if (std::abs(smp.Ticks[static_cast<size_t>(i)].Amplitude - last) > 1)
                break;
            loop = i;
        }
        if (length - loop < 4)
            loop = length - 1;
        // still decaying (a piano, a bell): the levels a tick over the last
        // 32, and a loop as long as a level takes, whose first tick slides
        // the volume down a level each time round
        const int span = std::min(32, length - 1);
        if (span >= 8) {
            const int from = smp.Ticks[static_cast<size_t>(length - 1 - span)].Amplitude;
            const double slope = (static_cast<double>(last) - from) / span;
            if (slope < -1.0 / 48 && last > 0) {
                const int every = std::clamp(static_cast<int>(std::lround(-1 / slope)), 2, 24);
                loop = length - every;
                for (int i = loop; i < length; i++)
                    smp.Ticks[static_cast<size_t>(i)].Amplitude = static_cast<uint8_t>(last);
                smp.Ticks[static_cast<size_t>(loop)].Amplitude_Sliding = true;
                smp.Ticks[static_cast<size_t>(loop)].Amplitude_Slide_Up = false;
            }
        }
    }
    smp.Length = static_cast<uint8_t>(length);
    smp.Loop = static_cast<uint8_t>(loop);
    smp.Enabled = true;
    return true;
}

std::string ToVts(const vt::Sample& sample) { return "[Sample]\n" + sample.ToString(); }

}  // namespace wavsample
