// libvt: Global Tracker (.gtr) to VTM converter (port of
// LibVT/Modules/GTR2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/GTR2VTM.h"

#include "vt/VTM.h"

#include <memory>
#include <stdexcept>
#include <string>

namespace vt {

namespace {

// data[i] as C# did it: an index outside the array throws (C#
// IndexOutOfRangeException, never caught by the callers).
uint8_t At(const std::vector<uint8_t>& data, int64_t i)
{
    if (i < 0 || i >= static_cast<int64_t>(data.size()))
        throw std::out_of_range("GTR2VTM: read outside the module");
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

// Char.IsWhiteSpace for the chars a byte maps to with (char)b (Latin-1).
bool IsWhiteSpace(uint8_t c)
{
    return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0x85 || c == 0xA0;
}

// string.TrimEnd() on a Latin-1 string.
std::string TrimEnd(std::string s)
{
    while (!s.empty() && IsWhiteSpace(static_cast<uint8_t>(s.back())))
        s.pop_back();

    return s;
}

// The Latin-1 chars as UTF-8 (std::string is UTF-8 in libvt).
std::string Latin1ToUtf8(const std::string& s)
{
    std::string result;

    for (char ch : s) {
        auto c = static_cast<uint8_t>(ch);

        if (c < 0x80) {
            result.push_back(static_cast<char>(c));
        } else {
            result.push_back(static_cast<char>(0xC0 | (c >> 6)));
            result.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }

    return result;
}

} // namespace

GTR GTR::FromBytes(const std::vector<uint8_t>& data)
{
    GTR gtr;
    gtr.Delay = StructByte(data, 0);

    for (size_t i = 0; i < gtr.ID.size(); i++)
        gtr.ID[i] = StructByte(data, 1 + i);

    gtr.Address = StructWord(data, 5);

    for (size_t i = 0; i < gtr.Name.size(); i++)
        gtr.Name[i] = StructByte(data, 7 + i);

    for (size_t i = 0; i < gtr.SamplesPointers.size(); i++)
        gtr.SamplesPointers[i] = StructWord(data, 39 + i * 2);

    for (size_t i = 0; i < gtr.OrnamentsPointers.size(); i++)
        gtr.OrnamentsPointers[i] = StructWord(data, 69 + i * 2);

    for (size_t i = 0; i < gtr.PatternsPointers.size(); i++) {
        for (size_t k = 0; k < 3; k++)
            gtr.PatternsPointers[i][k] = StructWord(data, 101 + i * 6 + k * 2);
    }

    gtr.NumberOfPositions = StructByte(data, 293);
    gtr.LoopPosition = StructByte(data, 294);
    return gtr;
}

uint8_t GTR::Positions(const std::vector<uint8_t>& data, int index)
{
    return StructByte(data, 295 + static_cast<size_t>(index));
}

bool GTR2VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _gtr = GTR::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    bool quit = false;
    int i, j, k;

    // Move(GTR.GTR_Name, _vtm.Title[1], 32);
    _vtm->Title = Latin1ToUtf8(TrimEnd(std::string(_gtr.Name.begin(), _gtr.Name.end())));
    _vtm->Author = "";
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = _gtr.Delay;
    _vtm->Positions.Loop = _gtr.LoopPosition;

    for (i = 0; i < 16; i++)
        _vtm->Ornaments[i] = nullptr;

    for (i = 1; i < 16; i++)
        _isOrnament[i] = false;

    for (i = 1; i < 32; i++)
        _vtm->Samples[i] = nullptr;

    for (i = 1; i < 17; i++)
        _isSample[i] = false;

    for (i = 0; i <= MaxPatternIndex; i++)
        _vtm->Patterns[i] = nullptr;

    _pos = 0;

    while (_pos <= _gtr.NumberOfPositions) {
        j = GTR::Positions(data, _pos) / 6;
        _vtm->Positions.Value[_pos] = j;
        _pos++;

        if (_vtm->Patterns[j] == nullptr) {
            _vtm->Patterns[j] = std::make_unique<Pattern>();

            for (k = 0; k < 3; k++) {
                _cOrn[k] = 0;
                _envEn[k] = false;
                _envT = 15;
                _skipCounter[k] = 0;
            }

            // Move(GTR.GTR_PatternsPointers[j], ChPtr, 6);
            _chPtr = _gtr.PatternsPointers.at(static_cast<size_t>(j));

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
            j = _gtr.OrnamentsPointers[i];
            ornament.Loop = At(data, j);
            ornament.Length = At(data, j + 1);

            j += 2;

            for (k = 0; k < ornament.Length; k++)
                ornament.Offsets[k] = static_cast<int8_t>(At(data, j + k));
        }
    }

    for (i = 1; i < 17; i++) {
        if (_isSample[i]) {
            j = _gtr.SamplesPointers[i - 1];

            if ((At(data, j) / 4 > MaxSampleLength - 1) || (At(data, j + 1) / 4 > MaxSampleLength))
                continue;

            _vtm->Samples[i] = std::make_unique<Sample>();
            Sample& sample = *_vtm->Samples[i];
            sample.Loop = static_cast<uint8_t>(At(data, j) / 4);
            sample.Length = static_cast<uint8_t>(At(data, j + 1) / 4);

            j += 2;

            for (k = 0; k < sample.Length; k++) {
                SampleTick& tick = sample.Ticks[k];
                tick = SampleTick{};
                // _vtm.Samples[i].Items[k].Add_to_Ton := WordPtr(@GTR.Index[j + k * 4 + 2])^;
                tick.AddToTone = static_cast<int16_t>(ToUInt16(data, j + k * 4 + 2));
                tick.Mixer_Noise = (static_cast<int8_t>(At(data, j + k * 4 + 1)) & 64) == 0;

                if (tick.Mixer_Noise) {
                    tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(At(data, j + k * 4 + 1) & 0x1F);

                    if ((tick.Add_to_Envelope_or_Noise & 0x10) != 0)
                        tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(tick.Add_to_Envelope_or_Noise | 0xF0);
                }

                tick.Amplitude = static_cast<uint8_t>(At(data, j + k * 4) & 15);
                tick.Mixer_Ton = (At(data, j + k * 4 + 1) & 32) == 0;
                tick.Envelope_Enabled = static_cast<int8_t>(At(data, j + k * 4 + 1)) < 0;
            }
        }
    }

    return result;
}

void GTR2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    int i;
    Line& line = _vtm->Patterns[patNum]->Lines[lnNum];
    ChannelLine& channel = line.Channel[chNum];

    _skipCounter[chNum] = 0;

    do {
        int val = At(data, _chPtr[chNum]);

        if (val >= 0x00 && val <= 0x5F) {
            channel.Note = static_cast<int8_t>(val);
            _chPtr[chNum]++;
            return;
        } else if (val >= 0x60 && val <= 0x6F) {
            i = val - 0x5F;
            _isSample[i] = true;
            channel.Sample = static_cast<uint8_t>(i);
        } else if (val >= 0x70 && val <= 0x7F) {
            i = val - 0x70;
            _cOrn[chNum] = static_cast<uint8_t>(i);

            if (i > 0)
                _isOrnament[i] = true;

            if (_envEn[chNum] && (_gtr.ID[3] == 0x10)) {
                channel.Envelope = static_cast<uint8_t>(_envT);
            } else {
                _envEn[chNum] = false;
                channel.Envelope = 15;
            }

            channel.Ornament = static_cast<uint8_t>(i);
        } else if (val >= 0x80 && val <= 0xBF) {
            _skipCounter[chNum] = static_cast<int8_t>(val - 0x80);
        } else if (val >= 0xC0 && val <= 0xCF) {
            _envEn[chNum] = true;
            i = val - 0xC0;

            if (i == 0)
                i = 9;
            else if (i == 15)
                i = 7;

            _envT = i;
            channel.Envelope = static_cast<uint8_t>(i);
            channel.Ornament = _cOrn[chNum];
            _chPtr[chNum]++;
            line.Envelope = At(data, _chPtr[chNum]);
        } else if (val >= 0xD0 && val <= 0xDF) {
            _chPtr[chNum]++;
            return;
        } else if (val >= 0xE0 && val <= 0xEF) {
            if (val == 0xE0) {
                channel.Note = -2;

                if (_gtr.ID[3] != 0x10) {
                    _chPtr[chNum]++;
                    return;
                }
            } else {  // covers 0xE1 .. 0xEF
                channel.Volume = static_cast<int8_t>(val - 0xE0);
            }
        }

        _chPtr[chNum]++;
    } while (true);
}

} // namespace vt
