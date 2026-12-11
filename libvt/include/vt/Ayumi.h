// libvt: the Ayumi AY/YM emulator (port of LibVT/AY/Ayumi.cs), render
// engine 2 and the WAV exporter's engine.
#pragma once

#include <array>
#include <cstdint>

namespace vt {

enum class EnvelopeShape {
    SlideUp,
    SlideDown,
    HoldBottom,
    HoldTop
};

class ToneChannel {
public:
    int TonePeriod = 1;
    int ToneCounter = 0;
    int Tone = 0;
    int ToneOff = 0;
    int NoiseOff = 0;
    int EnvelopeOn = 0;
    int Volume = 0;
    double PanLeft = 0.0;
    double PanRight = 0.0;
};

class Interpolator {
public:
    std::array<double, 5> Coeffs{};
    std::array<double, 5> History{};
};

class DCFilterFIR {
public:
    static constexpr int DelaySize = 1024 + 1; // Ayumi::DCFilterSize + 1
    double Sum = 0;
    std::array<double, DelaySize> Delay{};
};

class DCFilterIir {
public:
    double PoleR = 0;
    double PrevInput = 0;
    double PrevOutput = 0;
};

class Ayumi {
public:
    static constexpr int ToneChannels = 3;
    static constexpr int DecimateFactor = 8;
    static constexpr int FIRSize = 192;
    static constexpr int DCFilterSize = 1024;

    static const double AYDacTable[32];
    static const double YMDacTable[32];
    static const vt::EnvelopeShape EnvelopeShapes[16][2];
    static const double CoeffsTable[85];

    int SamRate = 0;
    std::array<ToneChannel, ToneChannels + 1> Channels{};
    int NoisePeriod = 0;
    int NoiseCounter = 0;
    int Noise = 0;
    int EnvelopeCounter = 0;
    int EnvelopePeriod = 0;
    int EnvelopeShape = 0;
    int EnvelopeSegment = 0;
    int Envelope = 0;
    std::array<double, 32> DACTable{};
    double Step = 0;
    double Position = 0;
    Interpolator InterpolatorLeft;
    Interpolator InterpolatorRight;
    std::array<double, FIRSize * 2 + 1> FIRLeft{};
    std::array<double, FIRSize * 2 + 1> FIRRIght{};
    int FIRIndex = 0;
    int DCType = 0;
    int DCCutOff = 0;
    vt::DCFilterFIR DCLeftFIR;
    vt::DCFilterFIR DCRightFIR;
    vt::DCFilterIir DCLeftIir;
    vt::DCFilterIir DCRightIir;
    int DCIndex = 0;
    double Left = 0.0;
    double Right = 0.0;

    Ayumi() = default;

    void Configure(bool isYM, double clockRate, int sampleRate, int adcType);
    void SetDCType(int value);
    void SetDCCutoff(int value);
    void ResetChip();
    void SetChipType(bool isYM);
    void SetChipFreq(double clockRate);
    void SetPan(int channelIndex, double pan, bool isEqp);
    void SetTone(int channelIndex, int period);
    void SetNoise(int period);
    void SetMixer(int channelIndex, int toneOff, int noiseOff, int envelopeOn);
    void SetVolume(int channelIndex, int volume);
    void SetEnvelope(int period);
    void ResetSegment();
    void SetEnvelopeShape(int shape);
    void SlideUp();
    void SlideDown();
    void HoldTop();
    void HoldBottom();
    int UpdateTone(int channelIndex);
    int UpdateNoise();
    void UpdateEnvelope();
    void UpdateMixer();
    double Decimate(double* x, int index);
    double DCFilterFIR(vt::DCFilterFIR& dc, int index, double x);
    double DCFilterIir(vt::DCFilterIir& dc, double x);
    void RemoveDC();
    void Process();
};

} // namespace vt
