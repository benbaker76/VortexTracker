#include "import/WavToSample.h"

#include <vt/Constants.h>

#include <algorithm>
#include <array>
#include <complex>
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

// In-place radix-2 FFT (n a power of two).
void Fft(std::vector<std::complex<double>>& v)
{
    const size_t n = v.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(v[i], v[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2 * 3.14159265358979323846 / static_cast<double>(len);
        const std::complex<double> w(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> u(1);
            for (size_t k = 0; k < len / 2; k++) {
                const std::complex<double> a = v[i + k], b = v[i + k + len / 2] * u;
                v[i + k] = a + b;
                v[i + k + len / 2] = a - b;
                u *= w;
            }
        }
    }
}

constexpr int FftSize = 1024;
constexpr double NoiseFloorHz = 1000;  // the noise's brightness is read above this (the drum's body is below)

// The spectral centroid above NoiseFloorHz of FftSize samples from `x`
// (Hann window); 0 if there's no energy there.
double Centroid(const float* x, int rate)
{
    std::vector<std::complex<double>> v(FftSize);
    for (int i = 0; i < FftSize; i++)
        v[static_cast<size_t>(i)] = x[i] * (0.5 - 0.5 * std::cos(2 * 3.14159265358979323846 * i / (FftSize - 1)));
    Fft(v);
    double sw = 0, s = 0;
    for (int k = static_cast<int>(NoiseFloorHz * FftSize / rate) + 1; k < FftSize / 2; k++) {
        const double f = static_cast<double>(k) * rate / FftSize;
        const double pw = std::norm(v[static_cast<size_t>(k)]);
        sw += pw * f;
        s += pw;
    }
    return s > 0 ? sw / s : 0;
}

// What the chip's noise at each period (1..31) measures as, the same way:
// random levels held for 16 x period chip clocks, heard at `rate`.
const std::array<double, 32>& NoiseCentroids(int chipFreq, int rate)
{
    static std::array<double, 32> c{};
    static int forChip = 0, forRate = 0;
    if (forChip == chipFreq && forRate == rate)
        return c;
    forChip = chipFreq;
    forRate = rate;
    uint32_t lfsr = 1;
    std::vector<float> buf(FftSize * 8);
    for (int n = 1; n < 32; n++) {
        const double hold = 16.0 * n / chipFreq;  // seconds a level lasts
        double t = 0;
        float level = 1;
        for (size_t i = 0; i < buf.size(); i++) {
            t += 1.0 / rate;
            while (t >= hold) {  // the AY's 17-bit register
                t -= hold;
                const uint32_t bit = ((lfsr >> 0) ^ (lfsr >> 3)) & 1;
                lfsr = (lfsr >> 1) | (bit << 16);
                level = (lfsr & 1) ? 1.0f : -1.0f;
            }
            buf[i] = level;
        }
        double sum = 0;
        for (int w = 0; w < 8; w++)
            sum += Centroid(&buf[static_cast<size_t>(w) * FftSize], rate);
        c[static_cast<size_t>(n)] = sum / 8;
    }
    c[0] = c[1];
    return c;
}

// The chip's levels in dB (0 at 15): YM's 32-step table at the volume
// steps (2 L + 1), or the AY's 16 (Introspec's measurements, as Ayumi has them).
double LevelDbOf(int level, bool ym)
{
    static const uint16_t ay[16] = {0x0000, 0x028F, 0x03B3, 0x0564, 0x07DC, 0x0BA9, 0x1083, 0x1B7C,
                                    0x2068, 0x347A, 0x4ACE, 0x5F72, 0x7E16, 0xA2A4, 0xCE3A, 0xFFFF};
    static const uint16_t ymt[32] = {0x0000, 0x0000, 0x0131, 0x01FA, 0x02CE, 0x0393, 0x045A, 0x0520,
                                     0x063D, 0x079A, 0x08FA, 0x0A57, 0x0C6D, 0x0EEF, 0x116C, 0x13E9,
                                     0x17AF, 0x1C70, 0x2137, 0x2603, 0x2D3A, 0x3628, 0x3F13, 0x47F6,
                                     0x556F, 0x6682, 0x77A6, 0x88D0, 0xA29A, 0xC20C, 0xE142, 0xFFFF};
    level = std::clamp(level, 0, 15);
    const double v = ym ? ymt[2 * level + 1] : ay[level];
    return v > 0 ? 20 * std::log10(v / 65535.0) : -100;
}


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

int NearestLevel(double db, bool ym)
{
    if (db <= -60)
        return 0;
    int best = 0;
    for (int l = 1; l <= 15; l++)
        if (std::abs(LevelDbOf(l, ym) - db) < std::abs(LevelDbOf(best, ym) - db))
            best = l;
    return best;
}

double LevelDb(int level, bool ym) { return LevelDbOf(level, ym); }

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

    // the pitch search: drums from 40 Hz; a note within an octave and a half
    // (no octave mistakes). The window holds two or three periods of the
    // lowest pitch looked for (one period reads a low tone as noise).
    const int minTau = std::max(2, audio.rate / 4000);
    int maxTau = audio.rate / 40;
    if (o.note >= 0)
        maxTau = std::min(maxTau, static_cast<int>(audio.rate / (NoteFrequency(o.note) / 2.5)));
    const int window = std::max(static_cast<int>(tickLen), (o.drum ? 2 : 3) * maxTau / (o.drum ? 1 : 2));
    struct Tick {
        double rms = 0;
        Pitch pitch;
        double centroid = 0;  // Hz, above NoiseFloorHz
    };
    std::vector<Tick> t(static_cast<size_t>(ticks));
    double maxRms = 0;
    for (int i = 0; i < ticks; i++) {
        const size_t a = start + static_cast<size_t>(i * tickLen);
        const size_t b = std::min(x.size(), start + static_cast<size_t>((i + 1) * tickLen));
        double s = 0;
        for (size_t j = a; j < b; j++)
            s += static_cast<double>(x[j]) * x[j];
        Tick& k = t[static_cast<size_t>(i)];
        k.rms = b > a ? std::sqrt(s / (b - a)) : 0;
        maxRms = std::max(maxRms, k.rms);
        // the windows centred on the tick (the first starts at the sound)
        const long centre = static_cast<long>(a + (b - a) / 2);
        const long ya = std::max(static_cast<long>(start), centre - window / 2);
        if (static_cast<size_t>(ya) + window + maxTau + 2 <= x.size())
            k.pitch = Yin(&x[static_cast<size_t>(ya)], window, minTau, maxTau, audio.rate);
        const long fa = std::max(static_cast<long>(start), centre - FftSize / 2);
        if (static_cast<size_t>(fa) + FftSize <= x.size())
            k.centroid = Centroid(&x[static_cast<size_t>(fa)], audio.rate);
    }

    if (o.drum && ticks >= 3) {
        // how periodic: the median of each tick and its neighbours
        std::vector<double> ap(static_cast<size_t>(ticks));
        for (int i = 0; i < ticks; i++)
            ap[static_cast<size_t>(i)] = t[static_cast<size_t>(i)].pitch.frequency > 0 ? t[static_cast<size_t>(i)].pitch.aperiodicity : 1.0;
        for (int i = 1; i + 1 < ticks; i++) {
            const double a = ap[static_cast<size_t>(i - 1)], b = ap[static_cast<size_t>(i)], c = ap[static_cast<size_t>(i + 1)];
            t[static_cast<size_t>(i)].pitch.aperiodicity = std::max(std::min(a, b), std::min(std::max(a, b), c));
        }
        // the pitch: one smooth curve, f_end + (f_start - f_end) e^(-t/T),
        // through the confident ticks (a drum's pitch read tick by tick jumps)
        std::vector<int> sure;
        for (int i = 0; i < ticks; i++) {
            const Tick& k = t[static_cast<size_t>(i)];
            if (k.pitch.frequency > 0 && k.pitch.aperiodicity < 0.3 && k.rms > maxRms * 0.05)
                sure.push_back(i);
        }
        if (sure.size() >= 3) {
            double bestErr = 1e300, bestT = 1, bestE = 0, bestD = 0;
            for (double T = 0.5; T < 80; T *= 1.15) {
                // least squares for f = e + d * u, u = e^(-t/T), weighted by loudness
                double sw = 0, su = 0, suu = 0, sf = 0, suf = 0;
                for (int i : sure) {
                    const double w = t[static_cast<size_t>(i)].rms, u = std::exp(-i / T), f = t[static_cast<size_t>(i)].pitch.frequency;
                    sw += w;
                    su += w * u;
                    suu += w * u * u;
                    sf += w * f;
                    suf += w * u * f;
                }
                const double det = sw * suu - su * su;
                if (std::abs(det) < 1e-12)
                    continue;
                const double e = (suu * sf - su * suf) / det, d = (sw * suf - su * sf) / det;
                double err = 0;
                for (int i : sure) {
                    const double f = e + d * std::exp(-i / T);
                    const double r = std::log(std::max(f, 1.0) / t[static_cast<size_t>(i)].pitch.frequency);
                    err += t[static_cast<size_t>(i)].rms * r * r;
                }
                if (err < bestErr) {
                    bestErr = err;
                    bestT = T;
                    bestE = e;
                    bestD = d;
                }
            }
            for (int i = 0; i < ticks; i++)
                t[static_cast<size_t>(i)].pitch.frequency = std::clamp(bestE + bestD * std::exp(-i / bestT), 20.0, 4000.0);
        } else {
            // too few readings to trust: one pitch, or none at all
            double f = 0;
            if (!sure.empty())
                f = t[static_cast<size_t>(sure[sure.size() / 2])].pitch.frequency;
            for (Tick& k : t) {
                k.pitch.frequency = f;
                if (f == 0)
                    k.pitch.aperiodicity = 1;
            }
        }
    }

    // the reference note: as given, else the tonal ticks' median pitch
    std::vector<double> heard;
    for (const Tick& k : t)
        if (k.pitch.frequency > 0 && k.pitch.aperiodicity < 0.3 && k.rms > maxRms * 0.05)
            heard.push_back(k.pitch.frequency);
    if (!heard.empty()) {
        std::nth_element(heard.begin(), heard.begin() + static_cast<long>(heard.size() / 2), heard.end());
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

    const std::array<double, 32>& noiseAt = NoiseCentroids(o.chipFreq, audio.rate);
    vt::Sample& smp = result.sample;
    smp = vt::Sample{};
    int lastHeard = 0;
    for (int i = 0; i < ticks; i++) {
        const Tick& k = t[static_cast<size_t>(i)];
        vt::SampleTick& s = smp.Ticks[static_cast<size_t>(i)];
        const double db = k.rms > 0 ? 20 * std::log10(k.rms / maxRms) : -100;
        s.Amplitude = static_cast<uint8_t>(NearestLevel(db, o.ym));
        const double ap = k.pitch.frequency > 0 ? k.pitch.aperiodicity : 1.0;
        bool tone, noise;
        if (o.drum) {
            tone = ap < 0.35;
            noise = ap > 0.25;
            // a low drum's tail is a tone (a kick's boom, a tom's), not noise
            if (k.pitch.frequency > 0 && k.pitch.frequency < 150 && ap < 0.6) {
                tone = true;
                noise = i < 2 && ap > 0.25;
            }
        } else {
            tone = true;
            noise = ap > 0.6 && i < 3;  // a breathy or struck attack
        }
        s.Mixer_Ton = tone;
        s.Mixer_Noise = noise;
        if (tone && k.pitch.frequency > 0 && (o.drum || ap < 0.5)) {
            const double cents = 1200 * std::log2(refPeriod / Period(k.pitch.frequency, o.chipFreq));
            // a melodic note's offsets: its vibrato and slides (an octave
            // out is a detection mistake); a drum's: its whole sweep
            if (o.drum || std::abs(cents) < 700)
                s.AddToTone = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(Period(k.pitch.frequency, o.chipFreq) - refPeriod)), -0xFFF, 0xFFF));
        } else if (i > 0) {
            s.AddToTone = smp.Ticks[static_cast<size_t>(i - 1)].AddToTone;
        }
        if (noise) {
            // the period whose noise is as bright (0..31: 16..31 as -16..-1,
            // the player adding it to the base noise 0 in 5 bits)
            int n = 31;
            if (k.centroid > 0) {
                n = 1;
                for (int p = 1; p < 32; p++)
                    if (std::abs(std::log(noiseAt[static_cast<size_t>(p)] / k.centroid)) <
                        std::abs(std::log(noiseAt[static_cast<size_t>(n)] / k.centroid)))
                        n = p;
            }
            s.Add_to_Envelope_or_Noise = static_cast<int8_t>(n >= 16 ? n - 32 : n);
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

bool HasVibrato(const vt::Sample& s)
{
    int lo = 0, hi = 0;
    const int from = std::min<int>(s.Loop, std::max(0, s.Length - 16));
    for (int i = from; i < s.Length; i++) {
        lo = std::min<int>(lo, s.Ticks[static_cast<size_t>(i)].AddToTone);
        hi = std::max<int>(hi, s.Ticks[static_cast<size_t>(i)].AddToTone);
    }
    return hi - lo >= 3;
}

void AddVibrato(vt::Sample& s, int depth, int cycle, int onset)
{
    if (depth <= 0 || cycle < 2 || s.Length < 1)
        return;
    int length = s.Length, loop = std::min<int>(s.Loop, length - 1);
    const vt::SampleTick& lt = s.Ticks[static_cast<size_t>(loop)];
    const bool silentEnd = loop == length - 1 && lt.Amplitude == 0 && !lt.Amplitude_Sliding;
    if (!silentEnd) {
        // the loop as whole cycles: its ticks repeated round to a multiple of
        // the cycle (a decaying loop's slide stays on its first tick only)
        const int loopLen = length - loop;
        const int newLen = std::min(vt::MaxSampleLength, cycle * std::max(1, static_cast<int>(std::lround(static_cast<double>(loopLen) / cycle))));
        std::vector<vt::SampleTick> body;
        for (int i = 0; i < newLen; i++) {
            vt::SampleTick t = s.Ticks[static_cast<size_t>(loop + i % loopLen)];
            if (i > 0)
                t.Amplitude_Sliding = false;
            body.push_back(t);
        }
        if (loop + newLen > vt::MaxSampleLength)
            loop = vt::MaxSampleLength - newLen;  // the attack gives way
        for (int i = 0; i < newLen; i++)
            s.Ticks[static_cast<size_t>(loop + i)] = body[static_cast<size_t>(i)];
        length = loop + newLen;
        onset = std::min(onset, loop);
    }
    const int end = silentEnd ? length - 1 : length;
    // ramp in over a cycle if the cycle fits before the loop
    const bool ramp = !silentEnd && loop - onset >= cycle;
    for (int i = std::max(0, onset); i < end; i++) {
        const double ph = 2 * 3.14159265358979323846 * (i - onset) / cycle;
        const double k = ramp ? std::min(1.0, static_cast<double>(i - onset) / cycle) : 1.0;
        vt::SampleTick& t = s.Ticks[static_cast<size_t>(i)];
        t.AddToTone = static_cast<int16_t>(std::clamp(t.AddToTone + static_cast<int>(std::lround(depth * k * std::sin(ph))), -0xFFF, 0xFFF));
    }
    s.Length = static_cast<uint8_t>(length);
    s.Loop = static_cast<uint8_t>(loop);
}

std::string ToVts(const vt::Sample& sample) { return "[Sample]\n" + sample.ToString(); }

}  // namespace wavsample
