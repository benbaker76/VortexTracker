// libvt: Pro Tracker 2.x module import (port of LibVT/Modules/PT22VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/PT22VTM.h"

#include "Modules/ModuleData.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"

#include <memory>

namespace vt {

using namespace moduledata;

PT2 PT2::FromBytes(const std::vector<uint8_t>& data)
{
    PT2 r;
    r.Delay = ByteOr0(data, 0);
    r.NumberOfPositions = ByteOr0(data, 1);
    r.LoopPosition = ByteOr0(data, 2);
    for (size_t i = 0; i < 32; i++)
        r.SamplePointers[i] = WordOr0(data, 3 + i * 2);
    for (size_t i = 0; i < 16; i++)
        r.OrnamentPointers[i] = WordOr0(data, 67 + i * 2);
    r.PatternsPointer = WordOr0(data, 99);
    for (size_t i = 0; i < 30; i++)
        r.MusicName[i] = ByteOr0(data, MusicNameOffset + i);
    return r;
}

bool PT22VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _pt2 = PT2::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    bool quit = false;
    int i, j, k;

    if (VTModule::DetectFeaturesLevel)
        _vtm->FeaturesLevel = vt::FeaturesLevel::PT35;

    if (VTModule::DetectModuleHeader)
        _vtm->HasHeader = false;

    // Move(PT2.PT2_MusicName, _vtm.Title[1], 30);
    _vtm->Title = ToUtf8(TrimEnd(CharsFromArray(_pt2.MusicName.data(), 30)));
    _vtm->Author = "";
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = _pt2.Delay;
    _vtm->Positions.Loop = _pt2.LoopPosition;

    for (i = 0; i < 256; i++)
        _vtm->Positions.Value[i] = 0;

    _vtm->Ornaments[0] = nullptr;

    for (i = 1; i < 16; i++) {
        const int p = _pt2.OrnamentPointers[i];

        if (p == 0) {
            _vtm->Ornaments[i] = nullptr;
        } else {
            _vtm->Ornaments[i] = std::make_unique<Ornament>();
            Ornament& orn = *_vtm->Ornaments[i];
            orn.Loop = Byte(data, p + 1);
            orn.Length = Byte(data, p);

            if ((orn.Length == 0) || (orn.Length > MaxOrnamentLength))
                orn.Length = MaxOrnamentLength;

            if (orn.Loop >= orn.Length)
                orn.Loop = orn.Length - 1;

            for (j = 0; j < orn.Length; j++)
                orn.Offsets.at(j) = static_cast<int8_t>(Byte(data, p + 2 + j));
        }
    }

    for (i = 1; i < 32; i++) {
        const int p = _pt2.SamplePointers[i];

        if (p == 0) {
            _vtm->Samples[i] = nullptr;
        } else {
            if (Byte(data, p + 1) > MaxSampleLength - 1)
                continue;

            if (Byte(data, p) > MaxSampleLength)
                continue;

            _vtm->Samples[i] = std::make_unique<Sample>();
            Sample& sam = *_vtm->Samples[i];
            sam.Loop = Byte(data, p + 1);
            sam.Length = Byte(data, p);

            if ((sam.Length == 0) || (sam.Length > MaxSampleLength))
                sam.Length = MaxSampleLength;

            if (sam.Loop >= sam.Length)
                sam.Loop = static_cast<uint8_t>(sam.Length - 1);

            for (j = 0; j < sam.Length; j++) {
                SampleTick& t = sam.Ticks.at(j);
                t = SampleTick();
                t.Envelope_Enabled = true;
                // C#: (short)(a + (b & 15) << 8) is (short)((a + (b & 15)) << 8)
                t.AddToTone = static_cast<int16_t>((Byte(data, p + j * 3 + 4) + (Byte(data, p + j * 3 + 3) & 15)) << 8);

                if ((Byte(data, p + j * 3 + 2) & 4) == 0)
                    t.AddToTone = static_cast<int16_t>(-t.AddToTone);

                t.Amplitude = static_cast<uint8_t>(Byte(data, p + j * 3 + 3) >> 4);
                t.Mixer_Noise = (Byte(data, p + j * 3 + 2) & 1) == 0;

                if (t.Mixer_Noise)
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>((Byte(data, p + j * 3 + 2) >> 3) & 31);

                if ((t.Add_to_Envelope_or_Noise & 0x10) != 0)
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>(t.Add_to_Envelope_or_Noise | 0xF0);

                t.Mixer_Ton = (Byte(data, p + j * 3 + 2) & 2) == 0;
            }
        }
    }
    for (i = 0; i <= MaxPatternIndex; i++)
        _vtm->Patterns[i] = nullptr;

    _pos = 0;

    while ((_pos < 256) && (Byte(data, PT2::PositionListOffset + _pos) < 128)) {
        j = Byte(data, PT2::PositionListOffset + _pos);

        _vtm->Positions.Value[_pos] = j;

        _pos++;

        if (_vtm->Patterns[j] == nullptr) {
            _vtm->Patterns[j] = std::make_unique<Pattern>();

            for (k = 0; k < 3; k++) {
                _prevOrn[k] = 0;
                _skipCounter[k] = 0;
                _skip[k] = 0;
            }

            // Move(PT2.Index[PT2.PT2_PatternsPointer + j * 6], ChPtr, 6);
            for (k = 0; k < 3; k++)
                _chPtr[k] = Word(data, _pt2.PatternsPointer + j * 6 + k * 2);

            _nsBase = 0;
            i = 0;

            quit = false;

            while ((i < MaxPatternLength) && !quit) {
                for (k = 0; k < 3; k++) {
                    _skipCounter[k]--;

                    if (_skipCounter[k] < 0) {
                        if ((k == 0) && (Byte(data, _chPtr[0]) == 0)) {
                            i--;
                            quit = true;
                            break;
                        }

                        PatternInterpreter(data, j, i, k);
                    }
                }
                if (i >= 0)
                    _vtm->Patterns[j]->Lines[i].Noise = static_cast<uint8_t>(_nsBase);

                i++;
            }

            _vtm->Patterns[j]->Length = i;
        }
    }
    _vtm->Positions.Length = _pos;

    return result;
}

void PT22VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    bool quit = false;
    Line& line = _vtm->Patterns[patNum]->Lines.at(lnNum);
    ChannelLine& cl = line.Channel[chNum];

    do {
        const uint8_t b = Byte(data, _chPtr[chNum]);

        if (b >= 0xE1) {
            cl.Sample = static_cast<uint8_t>(b - 0xE0);
        } else if (b == 0xE0) {
            cl.Note = -2;
            quit = true;
        } else if (b >= 0x80 && b <= 0xDF) {
            cl.Note = static_cast<int8_t>(b - 0x80);
            quit = true;
        } else if (b == 0x7F) {
            cl.Envelope = 15;
            cl.Ornament = _prevOrn[chNum];
        } else if (b >= 0x71 && b <= 0x7E) {
            cl.Ornament = _prevOrn[chNum];
            cl.Envelope = static_cast<uint8_t>(b - 0x70);

            _chPtr[chNum]++;

            // _vtm.Patterns[PatNum].Items[LnNum].Envelope := WordPtr(@PT2.Index[ChPtr[ChNum]]) ^;
            line.Envelope = Word(data, _chPtr[chNum]);

            _chPtr[chNum]++;
        } else if (b == 0x70) {
            quit = true;
        } else if (b >= 0x60 && b <= 0x6F) {
            _prevOrn[chNum] = static_cast<uint8_t>(b - 0x60);
            cl.Ornament = _prevOrn[chNum];

            if (cl.Envelope == 0)
                cl.Envelope = 15;
        } else if (b >= 0x20 && b <= 0x5F) {
            _skip[chNum] = static_cast<int8_t>(b - 0x20);
        } else if (b >= 0x10 && b <= 0x1F) {
            cl.Volume = static_cast<int8_t>(b - 0x10);
        } else if (b == 0xF) {
            cl.AdditionalCommand.Number = 11;
            _chPtr[chNum]++;
            cl.AdditionalCommand.Parameter = Byte(data, _chPtr[chNum]);
        } else if (b == 0xE) {
            cl.AdditionalCommand.Delay = 1;
            _chPtr[chNum]++;

            const uint8_t p = Byte(data, _chPtr[chNum]);
            if (static_cast<int8_t>(p) >= 0) {
                cl.AdditionalCommand.Number = 1;
                cl.AdditionalCommand.Parameter = p;
            } else {
                cl.AdditionalCommand.Number = 2;
                cl.AdditionalCommand.Parameter = static_cast<uint8_t>(-p);
            }
        } else if (b == 0xD) {
            cl.AdditionalCommand.Delay = 1;
            cl.AdditionalCommand.Number = 3;

            _chPtr[chNum]++;

            const uint8_t p = Byte(data, _chPtr[chNum]);
            if (static_cast<int8_t>(p) >= 0)
                cl.AdditionalCommand.Parameter = p;
            else
                cl.AdditionalCommand.Parameter = static_cast<uint8_t>(-p);

            _chPtr[chNum] += 2;
        } else if (b == 0xC) {
            cl.AdditionalCommand.Delay = 0;
            cl.AdditionalCommand.Number = 1;
            cl.AdditionalCommand.Parameter = 0;
        } else {
            _chPtr[chNum]++;
            _nsBase = Byte(data, _chPtr[chNum]);
        }

        _chPtr[chNum]++;
    } while (!quit);

    _skipCounter[chNum] = _skip[chNum];
}

} // namespace vt
