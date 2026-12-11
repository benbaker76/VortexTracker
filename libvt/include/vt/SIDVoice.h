// libvt: "SID voice" waveform playback on AY volume registers (port of
// LibVT/AY/SIDVoice.cs). Nothing in LibVT used it; ported as it was.
#pragma once

#include "vt/SoundChip.h"

#include <array>
#include <cstdint>
#include <span>

namespace vt {

class SIDVoice {
public:
    // [Flags]
    enum class SidMode : uint8_t {
        None = 0x00,
        SIDA = 0x01,
        SIDB = 0x02,
        SIDC = 0x04,
        SIDAB = SIDA | SIDB,
        SIDAC = SIDA | SIDC,
        SIDBC = SIDB | SIDC,
        SIDABC = SIDA | SIDB | SIDC,
        PSGA = 0x10,
        PSGB = 0x20,
        PSGC = 0x40,
        PSGAB = PSGA | PSGB,
        PSGAC = PSGA | PSGC,
        PSGBC = PSGB | PSGC,
        PSGABC = PSGA | PSGB | PSGC,
    };

    void ScaleWaveform(std::span<const uint8_t> ampTable, std::span<uint8_t> dst, std::span<const uint8_t> src,
                       int dstOffset, int srcOffset);
    // Throws std::domain_error where C# threw DivideByZeroException
    // (clock / (period << shift) == 0).
    uint16_t ClockByPeriod(uint32_t clock, uint16_t period, uint8_t shift);
    void SetClocks(uint32_t clock);
    void SetTimerRates(uint32_t timerRate, uint8_t resetValue);
    void Init(bool isHdmi);
    // Update at 15kHz
    void InterruptTick(AYRegisters& regs);
    // Update at 50Hz
    void Rout(AYRegisters& regs);
    void SetWaveformA(std::span<const uint8_t> waveform);
    void SetWaveformB(std::span<const uint8_t> waveform);
    void SetWaveformC(std::span<const uint8_t> waveform);

    // C# properties.
    uint8_t ShiftA() const { return _shiftA; }
    uint8_t ShiftB() const { return _shiftB; }
    uint8_t ShiftC() const { return _shiftC; }
    void SetShiftA(uint8_t value) { _shiftA = Clamp(value, 0, 4); }
    void SetShiftB(uint8_t value) { _shiftB = Clamp(value, 0, 4); }
    void SetShiftC(uint8_t value) { _shiftC = Clamp(value, 0, 4); }
    uint8_t WaveLenA() const { return _waveLenA; }
    uint8_t WaveLenB() const { return _waveLenB; }
    uint8_t WaveLenC() const { return _waveLenC; }
    // waveform must be 2, 4, 8, 16, or 32 ideally
    void SetWaveLenA(uint8_t value) { _waveLenA = Clamp(value, 2, 32); }
    void SetWaveLenB(uint8_t value) { _waveLenB = Clamp(value, 2, 32); }
    void SetWaveLenC(uint8_t value) { _waveLenC = Clamp(value, 2, 32); }
    // stored as unsigned, interpreted as signed
    int16_t DetuneA() const { return static_cast<int16_t>(_detuneA); }
    int16_t DetuneB() const { return static_cast<int16_t>(_detuneB); }
    int16_t DetuneC() const { return static_cast<int16_t>(_detuneC); }
    void SetDetuneA(int16_t value) { _detuneA = static_cast<uint16_t>(value); }
    void SetDetuneB(int16_t value) { _detuneB = static_cast<uint16_t>(value); }
    void SetDetuneC(int16_t value) { _detuneC = static_cast<uint16_t>(value); }

private:
    static uint8_t Clamp(uint8_t v, uint8_t lo, uint8_t hi) { return v < lo ? lo : (v > hi ? hi : v); }
    bool HasFlag(SidMode flag) const
    {
        return (static_cast<uint8_t>(_mode) & static_cast<uint8_t>(flag)) == static_cast<uint8_t>(flag);
    }

    static const std::array<uint8_t, 4096> _prescaleTab;
    static const std::array<uint8_t, 32> _defaultWaveform;

    SidMode _mode = SidMode::None;

    std::array<uint8_t, 32> _waveformA{};
    std::array<uint8_t, 32> _waveformB{};
    std::array<uint8_t, 32> _waveformC{};

    uint16_t _periodA = 0, _periodB = 0, _periodC = 0;
    uint16_t _detuneA = 0, _detuneB = 0, _detuneC = 0;

    uint16_t _tickA = 0, _tickB = 0, _tickC = 0;

    uint8_t _shiftA = 3;
    uint8_t _shiftB = 3;
    uint8_t _shiftC = 3;

    uint8_t _compareA = 0, _compareB = 0, _compareC = 0;
    uint8_t _waveLenA = 0, _waveLenB = 0, _waveLenC = 0;
    uint8_t _posA = 0, _posB = 0, _posC = 0;

    uint32_t _psgClockA = 0, _psgClockB = 0, _psgClockC = 0;

    uint32_t _timerRate = 0;
    uint8_t _50hzCount = 0;
    uint8_t _50hzReset = 0;

    uint16_t _resetA = 0;
    uint16_t _resetB = 0;
    uint16_t _resetC = 0;
};

} // namespace vt
