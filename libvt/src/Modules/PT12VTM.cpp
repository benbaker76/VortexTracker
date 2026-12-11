// libvt: Pro Tracker 1.x module import (port of LibVT/Modules/PT12VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/PT12VTM.h"

#include "Modules/ModuleData.h"
#include "vt/VTM.h"

#include <memory>

namespace vt {

using namespace moduledata;

PT1 PT1::FromBytes(const std::vector<uint8_t>& data)
{
    PT1 r;
    r.Delay = ByteOr0(data, 0);
    r.NumberOfPositions = ByteOr0(data, 1);
    r.LoopPosition = ByteOr0(data, 2);
    for (size_t i = 0; i < 16; i++)
        r.SamplesPointers[i] = WordOr0(data, 3 + i * 2);
    for (size_t i = 0; i < 16; i++)
        r.OrnamentsPointers[i] = WordOr0(data, 35 + i * 2);
    r.PatternsPointer = WordOr0(data, 67);
    for (size_t i = 0; i < 30; i++)
        r.MusicName[i] = ByteOr0(data, MusicNameOffset + i);
    return r;
}

bool PT12VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _pt1 = PT1::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    int i, j, k;

    // Move(PT1.PT1_MusicName, _vtm.Title[1], 30);
    _vtm->Title = ToUtf8(TrimEnd(CharsFromArray(_pt1.MusicName.data(), 30)));
    _vtm->Author = "";
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = _pt1.Delay;
    _vtm->Positions.Loop = _pt1.LoopPosition;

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

    while (_pos < _pt1.NumberOfPositions) {
        j = Byte(data, PT1::PositionListOffset + _pos);
        _vtm->Positions.Value[_pos] = j;

        _pos++;

        if (_vtm->Patterns[j] == nullptr) {
            _vtm->Patterns[j] = std::make_unique<Pattern>();

            for (k = 0; k < 3; k++) {
                _skipCounter[k] = 0;
                _skip[k] = 0;
            }

            // Move(PT1.Index[PT1.PT1_PatternsPointer + j * 6], ChPtr, 6);
            for (k = 0; k < 3; k++)
                _chPtr[k] = Word(data, _pt1.PatternsPointer + j * 6 + k * 2);

            i = 0;
            bool quit = false;

            while ((i < MaxPatternLength) && !quit) {
                for (k = 0; k < 3; k++) {
                    _skipCounter[k]--;

                    if (_skipCounter[k] < 0) {
                        if ((k == 0) && (Byte(data, _chPtr[0]) == 255)) {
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
            j = 0;

            _vtm->Ornaments[i] = std::make_unique<Ornament>();
            Ornament& orn = *_vtm->Ornaments[i];
            k = _orn2Sam[i] - 1;

            if (k < 0) {
                orn.Loop = 0;
                orn.Length = 32;
            } else {
                j = _pt1.SamplesPointers[k];
                orn.Length = Byte(data, j);
                orn.Loop = Byte(data, j + 1);
            }

            j = _pt1.OrnamentsPointers[i];

            for (k = 0; k < orn.Length; k++)
                orn.Offsets.at(k) = static_cast<int8_t>(Byte(data, j + k));
        }
    }

    for (i = 1; i < 17; i++) {
        if (_isSample[i]) {
            j = _pt1.SamplesPointers[i - 1];

            if ((Byte(data, j) > MaxSampleLength) || (Byte(data, j + 1) > MaxSampleLength - 1))
                continue;

            _vtm->Samples[i] = std::make_unique<Sample>();
            Sample& sam = *_vtm->Samples[i];
            sam.Length = Byte(data, j);
            sam.Loop = Byte(data, j + 1);

            j += 2;

            for (k = 0; k < sam.Length; k++) {
                SampleTick& t = sam.Ticks.at(k);
                t = SampleTick();
                // C#: (data[..] & 0xF0) << 4 + data[..]: the shift count is 4 + data
                t.AddToTone = static_cast<int16_t>(CsShl(Byte(data, j + k * 3) & 0xF0, 4 + Byte(data, j + k * 3 + 2)));

                if ((Byte(data, j + k * 3 + 1) & 32) == 0)
                    t.AddToTone = static_cast<int16_t>(-t.AddToTone);

                t.Amplitude = static_cast<uint8_t>(Byte(data, j + k * 3) & 15);
                t.Mixer_Noise = static_cast<int8_t>(Byte(data, j + k * 3 + 1)) >= 0;

                if (t.Mixer_Noise) {
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>(Byte(data, j + k * 3 + 1) & 0x1F);

                    if ((t.Add_to_Envelope_or_Noise & 0x10) != 0)
                        t.Add_to_Envelope_or_Noise = static_cast<int8_t>(t.Add_to_Envelope_or_Noise | 0xF0);
                }

                t.Mixer_Ton = (Byte(data, j + k * 3 + 1) & 64) == 0;
                t.Envelope_Enabled = true;
            }
        }
    }
    return result;
}

void PT12VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    bool quit = false;
    int i;
    Line& line = _vtm->Patterns[patNum]->Lines.at(lnNum);
    ChannelLine& cl = line.Channel[chNum];

    do {
        const uint8_t b = Byte(data, _chPtr[chNum]);

        if (b <= 0x5F) {
            cl.Note = static_cast<int8_t>(b);
            quit = true;
        } else if (b >= 0x60 && b <= 0x6F) {
            i = b - 0x5F;
            _cSam[chNum] = static_cast<uint8_t>(i);
            _isSample[i] = true;
            cl.Sample = static_cast<uint8_t>(i);
        } else if (b >= 0x70 && b <= 0x7F) {
            i = b - 0x70;
            _cOrn[chNum] = static_cast<uint8_t>(i);

            if (i > 0)
                _isOrnament[i] = true;

            if (cl.Envelope == 0)
                cl.Envelope = 15;

            cl.Ornament = static_cast<uint8_t>(i);
        } else if (b == 0x80) {
            cl.Note = -2;
            quit = true;
        } else if (b == 0x81) {
            cl.Envelope = 15;
            cl.Ornament = _cOrn[chNum];
        } else if (b >= 0x82 && b <= 0x8F) {
            cl.Envelope = static_cast<uint8_t>(b - 0x81);
            cl.Ornament = _cOrn[chNum];
            _chPtr[chNum]++;
            // _vtm.Patterns[PatNum].Items[LnNum].Envelope := WordPtr(@PT1.Index[ChPtr[ChNum]]) ^;
            line.Envelope = Word(data, _chPtr[chNum]);
            _chPtr[chNum]++;
        } else if (b == 0x90) {
            quit = true;
        } else if (b >= 0x91 && b <= 0xA0) {
            cl.AdditionalCommand.Number = 11;
            cl.AdditionalCommand.Parameter = static_cast<uint8_t>(b - 0x91);
        } else if (b >= 0xA1 && b <= 0xB0) {
            i = b - 0xA1;

            if (i == 0)
                i++;

            cl.Volume = static_cast<int8_t>(i);
        } else {
            _skip[chNum] = static_cast<int8_t>(b - 0xB1);
        }

        _chPtr[chNum]++;
    } while (!quit);

    if ((_cOrn[chNum] > 0) && (_orn2Sam[_cOrn[chNum]] == 0))
        _orn2Sam[_cOrn[chNum]] = _cSam[chNum];

    _skipCounter[chNum] = _skip[chNum];
}

} // namespace vt
