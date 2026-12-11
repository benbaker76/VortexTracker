// libvt: Flash Tracker (.fls) to VTM converter (port of
// LibVT/Modules/FLS2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/FLS2VTM.h"

#include "vt/VTM.h"

#include <memory>
#include <stdexcept>

namespace vt {

namespace {

// data[i] as C# did it: an index outside the array throws (C#
// IndexOutOfRangeException, never caught by the callers).
uint8_t At(const std::vector<uint8_t>& data, int64_t i)
{
    if (i < 0 || i >= static_cast<int64_t>(data.size()))
        throw std::out_of_range("FLS2VTM: read outside the module");
    return data[static_cast<size_t>(i)];
}

// BitConverter.ToUInt16(data, i)
uint16_t ToUInt16(const std::vector<uint8_t>& data, int64_t i)
{
    return static_cast<uint16_t>(At(data, i) | (At(data, i + 1) << 8));
}

// A field of a struct made by Helpers.CastToStruct: bytes past the end of a
// short module read as 0.
uint8_t StructByte(const std::vector<uint8_t>& data, size_t i)
{
    return i < data.size() ? data[i] : 0;
}

uint16_t StructWord(const std::vector<uint8_t>& data, size_t i)
{
    return static_cast<uint16_t>(StructByte(data, i) | (StructByte(data, i + 1) << 8));
}

} // namespace

FLS FLS::FromBytes(const std::vector<uint8_t>& data)
{
    FLS fls;
    fls.PositionsPointer = StructWord(data, 0);
    fls.OrnamentsPointer = StructWord(data, 2);
    fls.SamplesPointer = StructWord(data, 4);
    return fls;
}

std::array<uint16_t, 3> FLS2VTM::PatternsPointers(const std::vector<uint8_t>& data, int pattern)
{
    size_t offset = 6 + static_cast<size_t>(pattern - 1) * 6;
    return {StructWord(data, offset), StructWord(data, offset + 2), StructWord(data, offset + 4)};
}

bool FLS2VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _fls = FLS::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    bool quit = false;
    int i, j, k, l;

    _vtm->Title = "";
    _vtm->Author = "";
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = At(data, _fls.PositionsPointer);
    _vtm->Positions.Loop = 0;

    for (i = 0; i < 16; i++)
        _vtm->Ornaments[i] = nullptr;

    for (i = 1; i < 16; i++) {
        _isOrnament[i] = false;
        _orn2Sam[i] = 0;
    }

    for (i = 1; i < 32; i++)
        _vtm->Samples[i] = nullptr;

    for (i = 1; i < 17; i++)
        _isSample[i] = false;

    for (i = 0; i <= MaxPatternIndex; i++)
        _vtm->Patterns[i] = nullptr;

    for (k = 0; k < 3; k++) {
        _cSam[k] = 0;
        _cOrn[k] = 0;
    }

    _pos = 0;

    while ((_pos < 256) && (At(data, _pos + _fls.PositionsPointer + 1) != 0)) {
        j = At(data, _pos + _fls.PositionsPointer + 1);
        _vtm->Positions.Value[_pos] = j;
        _pos++;

        if (_vtm->Patterns[j] == nullptr) {
            _vtm->Patterns[j] = std::make_unique<Pattern>();

            for (k = 0; k < 3; k++) {
                _skipCounter[k] = 0;
                _skip[k] = 0;
            }

            // Move(FLS.FLS_PatternsPointers[j], ChPtr, 6);
            _chPtr = PatternsPointers(data, j);
            i = 0;
            quit = false;

            while ((i < MaxPatternLength) && !quit) {
                for (k = 0; k < 3; k++) {
                    _skipCounter[k]--;

                    if (_skipCounter[k] < 0) {
                        if ((k == 0) && (At(data, _chPtr[0]) == 255)) {
                            i--;
                            quit = true;
                            break;
                        }

                        PatternInterpreter(data, j, i, k);
                    }
                }

                i++;
            }

            _vtm->Patterns[j]->Length = i;
        }
    }

    _vtm->Positions.Length = _pos;

    for (i = 1; i < 16; i++) {
        if (_isOrnament[i]) {
            _vtm->Ornaments[i] = std::make_unique<Ornament>();
            Ornament& ornament = *_vtm->Ornaments[i];
            k = _orn2Sam[i] - 1;
            j = _fls.SamplesPointer + k * 4;
            l = 0;

            if (k >= 0)
                l = At(data, j);

            if (l == 0) {
                ornament.Loop = 0;
                ornament.Length = 32;
            } else {
                ornament.Loop = l - 1;

                if (ornament.Loop > 31)
                    ornament.Loop = 31;

                ornament.Length = l - 1 + At(data, j + 1);

                if (ornament.Length > 32)
                    ornament.Length = 32;

                if (ornament.Length == 0)
                    ornament.Length++;

                if (ornament.Loop >= ornament.Length)
                    ornament.Loop = ornament.Length - 1;

                l = ornament.Loop + 1;

                if (ornament.Length < 32) {
                    ornament.Length += 33 - l;
                    ornament.Loop = 32;
                }
            }

            // j := WordPtr(@FLS.Index[FLS.FLS_OrnamentsPointer + (i - 1) * 2])^;
            j = ToUInt16(data, _fls.OrnamentsPointer + (i - 1) * 2);

            for (k = 0; k < 32; k++)
                ornament.Offsets[k] = static_cast<int8_t>(At(data, j + k));

            for (k = 32; k < ornament.Length; k++)
                ornament.Offsets[k] = ornament.Offsets[k + l - 33];
        }
    }

    for (i = 1; i < 17; i++) {
        if (_isSample[i]) {
            _vtm->Samples[i] = std::make_unique<Sample>();
            Sample& sample = *_vtm->Samples[i];
            j = _fls.SamplesPointer + (i - 1) * 4;
            l = At(data, j);

            if (l == 0) {
                sample.Length = 33;
                sample.Loop = 32;
            } else {
                sample.Loop = static_cast<uint8_t>(l - 1);

                if (sample.Loop > 31)
                    sample.Loop = 31;

                sample.Length = static_cast<uint8_t>(l - 1 + At(data, j + 1));

                if (sample.Length > 32)
                    sample.Length = 32;

                if (sample.Length == 0)
                    sample.Length++;

                if (sample.Loop >= sample.Length) {
                    // C# (and the Delphi it came from) reads Samples[j] here,
                    // j being the sample's offset in the module, not i:
                    // outside the array or a null sample, it threw.
                    if (j < 0 || j >= static_cast<int>(_vtm->Samples.size()))
                        throw std::out_of_range("FLS2VTM: sample index outside VTM.Samples");

                    if (_vtm->Samples[j] == nullptr)
                        throw std::runtime_error("FLS2VTM: null sample");

                    sample.Loop = static_cast<uint8_t>(_vtm->Samples[j]->Length - 1);
                }

                l = sample.Loop + 1;

                if (sample.Length < 32) {
                    sample.Length = static_cast<uint8_t>(sample.Length + static_cast<uint8_t>(33 - l));
                    sample.Loop = 32;
                }
            }

            // j := WordPtr(@FLS.Index[j + 2])^;
            j = ToUInt16(data, j + 2);

            for (k = 0; k < 32; k++) {
                SampleTick& tick = sample.Ticks[k];
                tick = SampleTick{};
                tick.Amplitude = static_cast<uint8_t>(At(data, j + k * 3) & 15);
                tick.Mixer_Noise = static_cast<int8_t>(At(data, j + k * 3 + 1)) >= 0;

                if (tick.Mixer_Noise) {
                    tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(At(data, j + k * 3 + 1) & 0x1F);

                    if ((tick.Add_to_Envelope_or_Noise & 0x10) != 0)
                        tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(tick.Add_to_Envelope_or_Noise | 0xF0);
                }

                tick.Mixer_Ton = (At(data, j + k * 3 + 1) & 64) == 0;
                // C#: (short)(((ushort)data[..] & 0xF0) << 4 + data[.. + 2]): '+'
                // binds tighter than '<<', and an int shift count is taken & 31.
                {
                    uint32_t value = static_cast<uint32_t>(At(data, j + k * 3) & 0xF0);
                    int shift = (4 + At(data, j + k * 3 + 2)) & 31;
                    tick.AddToTone = static_cast<int16_t>(static_cast<uint16_t>(value << shift));
                }

                if ((At(data, j + k * 3 + 1) & 32) == 0)
                    tick.AddToTone = static_cast<int16_t>(-static_cast<int>(tick.AddToTone));

                tick.Envelope_Enabled = true;
            }

            if (l == 0) {
                sample.Ticks[32] = SampleTick{};
            } else {
                // C# shares the tick objects here (SampleTick is a class);
                // nothing changes them afterwards, so copies are the same.
                for (k = 32; k < sample.Length; k++)
                    sample.Ticks[k] = sample.Ticks[k + l - 33];
            }
        }
    }

    return result;
}

void FLS2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    bool quit;
    int i;
    quit = false;
    Line& line = _vtm->Patterns[patNum]->Lines[lnNum];
    ChannelLine& channel = line.Channel[chNum];

    do {
        uint8_t c = At(data, _chPtr[chNum]);

        if (c <= 0x5F) {
            channel.Note = static_cast<int8_t>(c);
            quit = true;
        } else if (c >= 0x60 && c <= 0x6F) {
            i = c - 0x5F;
            _cSam[chNum] = static_cast<uint8_t>(i);
            _isSample[i] = true;
            channel.Sample = static_cast<uint8_t>(i);
        } else if (c == 0x70) {
            _cOrn[chNum] = 0;
            channel.Envelope = 15;
            channel.Ornament = 0;
        } else if (c >= 0x71 && c <= 0x7F) {
            i = c - 0x70;
            _cOrn[chNum] = static_cast<uint8_t>(i);
            _isOrnament[i] = true;
            channel.Envelope = 15;
            channel.Ornament = static_cast<uint8_t>(i);
        } else if (c == 0x80) {
            channel.Note = -2;
            quit = true;
        } else if (c == 0x81) {
            quit = true;
        } else if (c >= 0x82 && c <= 0x8E) {
            channel.Envelope = static_cast<uint8_t>(c - 0x80);
            channel.Ornament = 0;
            _chPtr[chNum]++;
            line.Envelope = At(data, _chPtr[chNum]);
        } else {
            _skip[chNum] = static_cast<int8_t>(c - 0xA1);
        }

        _chPtr[chNum]++;
    } while (!quit);

    if ((_cOrn[chNum] > 0) && (_orn2Sam[_cOrn[chNum]] == 0))
        _orn2Sam[_cOrn[chNum]] = _cSam[chNum];

    _skipCounter[chNum] = _skip[chNum];
}

} // namespace vt
