// libvt: Pro Tracker 3.x module import (port of LibVT/Modules/PT32VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/PT32VTM.h"

#include "Modules/ModuleData.h"
#include "Modules/ModuleMessages.h"
#include "vt/Main.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"

#include <memory>

namespace vt {

using namespace moduledata;

PT3 PT3::FromBytes(const std::vector<uint8_t>& data)
{
    PT3 r;
    for (size_t i = 0; i < 99; i++)
        r.Name[i] = ByteOr0(data, i);
    r.Table = ByteOr0(data, 99);
    r.Delay = ByteOr0(data, 100);
    r.NumberOfPositions = ByteOr0(data, 101);
    r.LoopPosition = ByteOr0(data, 102);
    r.PatternsPointer = WordOr0(data, 103);
    for (size_t i = 0; i < 32; i++)
        r.SamplePointers[i] = WordOr0(data, 105 + i * 2);
    for (size_t i = 0; i < 16; i++)
        r.OrnamentPointers[i] = WordOr0(data, 169 + i * 2);
    return r;
}

void PT3::ToBytes(std::vector<uint8_t>& data) const
{
    for (int i = 0; i < 99; i++)
        SetByte(data, i, Name[i]);
    SetByte(data, 99, Table);
    SetByte(data, 100, Delay);
    SetByte(data, 101, NumberOfPositions);
    SetByte(data, 102, LoopPosition);
    SetWord(data, 103, PatternsPointer);
    for (int i = 0; i < 32; i++)
        SetWord(data, 105 + i * 2, SamplePointers[i]);
    for (int i = 0; i < 16; i++)
        SetWord(data, 169 + i * 2, OrnamentPointers[i]);
}

namespace {

// Helpers.StrLComp(Encoding.ASCII.GetString(name), s, n) == 0: the first n
// chars agree (bytes > 0x7F became '?', which never matches the ASCII ids).
bool NameStartsWith(const std::array<uint8_t, 99>& name, const char* s, int n)
{
    const std::u16string str1 = AsciiFromBytes(name.data(), name.size());
    for (int i = 0; i < n; i++) {
        const char16_t c1 = i < static_cast<int>(str1.size()) ? str1[i] : u'\0';
        const char16_t c2 = static_cast<char16_t>(static_cast<unsigned char>(s[i]));
        if (c1 != c2)
            return false;
        if (c1 == u'\0')
            break;
    }
    return true;
}

} // namespace

bool PT32VTM::Initialize(const std::vector<uint8_t>& data, int fSize, VTM& vtm1, std::unique_ptr<VTM>& vtm2)
{
    _pt3 = PT3::FromBytes(data);
    _vtm = &vtm1;

    bool result = true;
    int i, j, k, kk;

    if (VTModule::DetectFeaturesLevel) {
        if (NameStartsWith(_pt3.Name, "ProTracker 3.", 13)) {
            if (_pt3.Name[13] >= 0x30 && _pt3.Name[13] <= 0x35)
                vtm1.FeaturesLevel = vt::FeaturesLevel::PT35;
            else if (_pt3.Name[13] >= 0x37 && _pt3.Name[13] <= 0x39)
                vtm1.FeaturesLevel = vt::FeaturesLevel::PT37;
            else
                vtm1.FeaturesLevel = vt::FeaturesLevel::VTII_PT36;
        } else if (NameStartsWith(_pt3.Name, "Vortex Tracker II", 17)) {
            vtm1.FeaturesLevel = vt::FeaturesLevel::VTII_PT36;
        } else {
            vtm1.FeaturesLevel = vt::FeaturesLevel::PT35;
        }
    }

    if (VTModule::DetectModuleHeader)
        vtm1.HasHeader = !NameStartsWith(_pt3.Name, "ProTracker 3.", 13);

    // Move(PT3.PT3_Name[$1E], VTM1.Title[1], 32);
    // Move(PT3.PT3_Name[$42], VTM1.Author[1], 32);
    vtm1.Title = ToUtf8(TrimEnd(AsciiFromBytes(_pt3.Name.data() + 0x1E, 32)));
    vtm1.Author = ToUtf8(TrimEnd(AsciiFromBytes(_pt3.Name.data() + 0x42, 32)));
    vtm1.NoteTable = static_cast<NoteTableType>(_pt3.Table);
    vtm1.InitialDelay = _pt3.Delay;
    vtm1.Positions.Loop = _pt3.LoopPosition;

    for (i = 0; i < 256; i++)
        vtm1.Positions.Value[i] = 0;

    vtm1.Ornaments[0] = nullptr;

    for (i = 1; i < 16; i++) {
        const int p = _pt3.OrnamentPointers[i];

        if (p == 0) {
            vtm1.Ornaments[i] = nullptr;
        } else {
            vtm1.Ornaments[i] = std::make_unique<Ornament>();
            Ornament& orn = *vtm1.Ornaments[i];
            orn.Loop = Byte(data, p);
            orn.Length = Byte(data, p + 1);
            for (j = 0; j < orn.Length; j++)
                orn.Offsets.at(j) = static_cast<int8_t>(Byte(data, p + 2 + j));
        }
    }

    for (i = 16; i < 32; i++)
        vtm1.Ornaments[i] = nullptr;

    for (i = 1; i < 32; i++) {
        const int p = _pt3.SamplePointers[i];

        if (p == 0) {
            vtm1.Samples[i] = nullptr;
        } else {
            if ((Byte(data, p) > MaxSampleLength - 1) || (Byte(data, p + 1) > MaxSampleLength))
                continue;

            vtm1.Samples[i] = std::make_unique<Sample>();
            Sample& sam = *vtm1.Samples[i];
            sam.Loop = Byte(data, p);
            sam.Length = Byte(data, p + 1);

            for (j = 0; j < sam.Length; j++) {
                SampleTick& t = sam.Ticks.at(j);
                // VTM1.Samples[i].Items[j].Add_to_Ton := WordPtr(@PT3.Index[PT3.PT3_SamplePointers[i] + j * 4 + 4]) ^;
                t.AddToTone = static_cast<int16_t>(Word(data, p + j * 4 + 4));
                t.Ton_Accumulation = (Byte(data, p + j * 4 + 3) & 0x40) != 0;
                t.Amplitude = static_cast<uint8_t>(Byte(data, p + j * 4 + 3) & 0xF);
                t.Amplitude_Sliding = (Byte(data, p + j * 4 + 2) & 0x80) != 0;
                t.Amplitude_Slide_Up = (Byte(data, p + j * 4 + 2) & 0x40) != 0;
                t.Envelope_Enabled = (Byte(data, p + j * 4 + 2) & 1) == 0;
                t.Envelope_or_Noise_Accumulation = (Byte(data, p + j * 4 + 3) & 0x20) != 0;
                t.Add_to_Envelope_or_Noise = static_cast<int8_t>(Byte(data, p + j * 4 + 2) >> 1);

                if ((t.Add_to_Envelope_or_Noise & 0x10) != 0)
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>(t.Add_to_Envelope_or_Noise | 0xF0);
                else
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>(t.Add_to_Envelope_or_Noise & 15);

                t.Mixer_Ton = (Byte(data, p + j * 4 + 3) & 0x10) == 0;
                t.Mixer_Noise = (Byte(data, p + j * 4 + 3) & 0x80) == 0;
            }
        }
    }

    for (i = 0; i <= MaxPatternIndex; i++)
        vtm1.Patterns[i] = nullptr;

    vtm2.reset();
    _ts = _pt3.Name[98];

    if (((_ts != 0x20) && (_pt3.Name[13] >= '7' && _pt3.Name[13] <= '9')) || FoundPT36TS(data, fSize, vtm1, vtm2))
        vtm2 = std::make_unique<VTM>(vtm1);  // VTM.Clone()

    _pos = 0;

    while (_pos < 256 && Byte(data, _pos + 0xC9) != 255) {
        j = Byte(data, _pos + 0xC9) / 3;
        if (vtm2 != nullptr) {
            j = _ts - j - 1;
            vtm2->Positions.Value[_pos] = j;
        }

        vtm1.Positions.Value[_pos] = j;

        _pos++;

        if (vtm2 != nullptr) {
            DecodePattern(data, *vtm2, j, j);
            DecodePattern(data, vtm1, j, _ts - j - 1);

            Pattern& pat1 = *vtm1.Patterns.at(j);
            Pattern& pat2 = *vtm2->Patterns.at(j);

            for (i = 0; i < MaxPatternLength; i++) {
                bool tset = false;

                for (k = 2; k >= 0; k--) {
                    if (pat2.Lines[i].Channel[k].AdditionalCommand.Number == 11) {
                        for (kk = 2; kk >= 0; kk--) {
                            if (pat1.Lines[i].Channel[kk].AdditionalCommand.Number == 0 ||
                                pat1.Lines[i].Channel[kk].AdditionalCommand.Number == 11) {
                                pat1.Lines[i].Channel[kk].AdditionalCommand = pat2.Lines[i].Channel[k].AdditionalCommand;
                                break;
                            }
                        }
                        tset = true;
                        break;
                    }
                }

                if (!tset) {
                    for (k = 2; k >= 0; k--) {
                        if (pat1.Lines[i].Channel[k].AdditionalCommand.Number == 11) {
                            for (kk = 2; kk >= 0; kk--) {
                                if (pat2.Lines[i].Channel[kk].AdditionalCommand.Number == 0) {
                                    pat2.Lines[i].Channel[kk].AdditionalCommand = pat1.Lines[i].Channel[k].AdditionalCommand;
                                    break;
                                }
                            }
                            break;
                        }
                    }
                }
            }
        } else {
            DecodePattern(data, vtm1, j, j);
        }
    }

    vtm1.Positions.Length = _pos;

    if (vtm2 != nullptr)
        vtm2->Positions.Length = _pos;

    return result;
}

void PT32VTM::PatternInterpreter(const std::vector<uint8_t>& data, VTM& vtm, int patNum, int lnNum, int chNum)
{
    int16_t tmp = 0;
    bool quit = false;
    Line& line = vtm.Patterns.at(patNum)->Lines.at(lnNum);
    ChannelLine& cl = line.Channel[chNum];
    AdditionalCommand& cmd = cl.AdditionalCommand;

    do {
        const uint8_t b = Byte(data, _chPtr[chNum]);

        if (b >= 0xF0) {
            cl.Envelope = 15;
            _prevOrn[chNum] = static_cast<uint8_t>(b - 0xF0);
            cl.Ornament = _prevOrn[chNum];
            _chPtr[chNum]++;
            cl.Sample = static_cast<uint8_t>(Byte(data, _chPtr[chNum]) / 2);
        } else if (b >= 0xD1 && b <= 0xEF) {
            cl.Sample = static_cast<uint8_t>(b - 0xD0);
        } else if (b == 0xD0) {
            quit = true;
        } else if (b >= 0xC1 && b <= 0xCF) {
            cl.Volume = static_cast<int8_t>(b - 0xC0);
        } else if (b == 0xC0) {
            cl.Note = -2;
            quit = true;
        } else if (b >= 0xB2 && b <= 0xBF) {
            cl.Envelope = static_cast<uint8_t>(b - 0xB1);
            cl.Ornament = _prevOrn[chNum];
            _chPtr[chNum]++;
            line.Envelope = static_cast<uint16_t>(Byte(data, _chPtr[chNum]) << 8);
            _chPtr[chNum]++;
            line.Envelope = static_cast<uint16_t>(line.Envelope + Byte(data, _chPtr[chNum]));
        } else if (b == 0xB1) {
            _chPtr[chNum]++;
            _skip[chNum] = Byte(data, _chPtr[chNum]);
        } else if (b == 0xB0) {
            cl.Envelope = 15;
            cl.Ornament = _prevOrn[chNum];
        } else if (b >= 0x50 && b <= 0xAF) {
            cl.Note = static_cast<int8_t>(b - 0x50);
            quit = true;
        } else if (b >= 0x40 && b <= 0x4F) {
            if (b == 0x40) {
                // only for Orn #0 from PT3.69
                if (cl.Envelope == 0)
                    cl.Envelope = 15;
            }
            _prevOrn[chNum] = static_cast<uint8_t>(b - 0x40);
            cl.Ornament = _prevOrn[chNum];
        } else if (b >= 0x20 && b <= 0x3F) {
            _nsBase = b - 0x20;
        } else if (b >= 0x10 && b <= 0x1F) {
            if (b == 0x10) {
                cl.Envelope = 15;
            } else {
                cl.Envelope = static_cast<uint8_t>(b - 0x10);
                _chPtr[chNum]++;
                line.Envelope = static_cast<uint16_t>(Byte(data, _chPtr[chNum]) << 8);
                _chPtr[chNum]++;
                line.Envelope = static_cast<uint16_t>(line.Envelope + Byte(data, _chPtr[chNum]));
            }
            cl.Ornament = _prevOrn[chNum];
            _chPtr[chNum]++;
            cl.Sample = static_cast<uint8_t>(Byte(data, _chPtr[chNum]) / 2);
        } else if (b >= 0x8 && b <= 0x9) {
            cmd.Number = b;
        } else if (b >= 0x1 && b <= 0x5) {
            cmd.Number = b;
        }

        _chPtr[chNum]++;
    } while (!quit);

    switch (cmd.Number) {
    case 1:
        cmd.Delay = Byte(data, _chPtr[chNum]);
        _chPtr[chNum]++;
        // move(PT3.Index[ChPtr[ChNum]], Tmp, 2);
        tmp = SWord(data, _chPtr[chNum]);
        if (tmp < 0) {
            cmd.Number++;
            cmd.Parameter = static_cast<uint8_t>(-tmp);
        } else {
            cmd.Parameter = static_cast<uint8_t>(tmp);
        }
        _chPtr[chNum] += 2;
        break;
    case 2:
        cmd.Number++;
        cmd.Delay = Byte(data, _chPtr[chNum]);
        _chPtr[chNum] += 3;
        // move(PT3.Index[ChPtr[ChNum]], Tmp, 2);
        tmp = SWord(data, _chPtr[chNum]);
        if (tmp < 0)
            cmd.Parameter = static_cast<uint8_t>(-tmp);
        else
            cmd.Parameter = static_cast<uint8_t>(tmp);
        _chPtr[chNum] += 2;
        break;
    case 3:
    case 4:
        cmd.Number++;
        cmd.Parameter = Byte(data, _chPtr[chNum]);
        _chPtr[chNum]++;
        break;
    case 5:
        cmd.Number++;
        cmd.Parameter = static_cast<uint8_t>(Byte(data, _chPtr[chNum]) << 4);
        _chPtr[chNum]++;
        cmd.Parameter = static_cast<uint8_t>(cmd.Parameter + Byte(data, _chPtr[chNum]));
        _chPtr[chNum]++;
        break;
    case 8:
        cmd.Number++;
        cmd.Delay = Byte(data, _chPtr[chNum]);
        _chPtr[chNum]++;
        // move(PT3.Index[ChPtr[ChNum]], Tmp, 2);
        tmp = SWord(data, _chPtr[chNum]);
        if (tmp < 0) {
            cmd.Number++;
            cmd.Parameter = static_cast<uint8_t>(-tmp);
        } else {
            cmd.Parameter = static_cast<uint8_t>(tmp);
        }
        _chPtr[chNum] += 2;
        break;
    case 9:
        cmd.Number = 0xB;
        cmd.Parameter = Byte(data, _chPtr[chNum]);
        _chPtr[chNum]++;
        break;
    default:
        break;
    }

    _skipCounter[chNum] = _skip[chNum];
}

void PT32VTM::DecodePattern(const std::vector<uint8_t>& data, VTM& vtm, int j, int jj)
{
    int i, k;
    bool quit = false;

    if (vtm.Patterns.at(j) == nullptr) {
        vtm.Patterns.at(j) = std::make_unique<Pattern>();
        Pattern& pat = *vtm.Patterns.at(j);

        for (k = 0; k < 3; k++) {
            _prevOrn[k] = 0;
            _skipCounter[k] = 1;
            _skip[k] = 1;
        }

        // move(PT3.Index[PT3.PT3_PatternsPointer + jj * 6], ChPtr, 6);
        for (k = 0; k < 3; k++)
            _chPtr[k] = Word(data, _pt3.PatternsPointer + jj * 6 + k * 2);

        _nsBase = 0;
        i = 0;

        while (i < MaxPatternLength && !quit) {
            for (k = 0; k < 3; k++) {
                _skipCounter[k]--;

                if (_skipCounter[k] == 0) {
                    if (k == 0 && Byte(data, _chPtr[0]) == 0) {
                        i--;
                        quit = true;
                        break;
                    }

                    PatternInterpreter(data, vtm, j, i, k);
                }
            }

            if (i >= 0)
                pat.Lines[i].Noise = static_cast<uint8_t>(_nsBase);

            i++;
        }

        pat.Length = i;
    }
}

bool PT32VTM::FoundPT36TS(const std::vector<uint8_t>& data, int fSize, VTM& vtm1, std::unique_ptr<VTM>& vtm2)
{
    bool result = false;
    int j1, j2, k;
    int pos = 0;

    if (_pt3.Name[13] != '6')
        return result;

    while (pos < 256 && Byte(data, pos + 0xC9) != 255) {
        j1 = Byte(data, pos + 0xC9) / 3;

        if (j1 < 0x30 / 2)
            return result;

        j2 = 0x30 - j1 - 1;
        // move(PT3.Index[PT3.PT3_PatternsPointer + j2 * 6], ChPtr, 6);
        for (k = 0; k < 3; k++)
            _chPtr[k] = Word(data, _pt3.PatternsPointer + j2 * 6 + k * 2);

        for (k = 0; k < 3; k++) {
            if (_chPtr[k] < 100 || _chPtr[k] >= fSize - 4)
                return result;
        }

        pos++;
    }

    if (ShowMessageBox("This PT 3.6 Module May Contain Turbo Sound Data. Try To Import?", Main::ProductName,
                       MyMessageBoxButtons::YesNo, MyMessageBoxIcon::Question) != 6)
        return result;

    _ts = 0x30;

    return true;
}

} // namespace vt
