// libvt: Sound Tracker (compiled) module import (port of LibVT/Modules/STC2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/STC2VTM.h"

#include "Modules/ModuleData.h"
#include "vt/VTM.h"

#include <memory>
#include <string>

namespace vt {

using namespace moduledata;

ST ST::FromBytes(const std::vector<uint8_t>& data)
{
    ST r;
    r.Delay = ByteOr0(data, 0);
    r.PositionsPointer = WordOr0(data, 1);
    r.OrnamentsPointer = WordOr0(data, 3);
    r.PatternsPointer = WordOr0(data, 5);
    for (size_t i = 0; i < 18; i++)
        r.Name[i] = ByteOr0(data, 7 + i);
    r.Size = WordOr0(data, 25);
    return r;
}

bool STC2VTM::Initialize(const std::vector<uint8_t>& data, int fSize, VTM& vtm)
{
    _stc = ST::FromBytes(data);
    _vtm = &vtm;
    bool result = true;
    bool quit = false;
    int i, j, k, l, n;

    // Move(STC.ST_Name, _vtm.Title[1], 18);
    std::u16string title = AsciiFromBytes(_stc.Name.data(), 18);
    if ((title == u"SONG BY ST COMPILE") ||
        (title == u"SONG BY MB COMPILE") ||
        (title == u"SONG BY ST-COMPILE") ||
        (title == u"SOUND TRACKER v1.1") ||
        (title == u"S.T.FULL EDITION  ") ||
        (title == u"S.T.FULL EDITION ") ||
        (title == u"SOUND TRACKER v1.3")) {
        title.clear();
    } else {
        if (_stc.Size != fSize) {
            if ((_stc.Size & 255) >= 32 && (_stc.Size & 255) <= 127) {
                // C#: Title + ((char)Size & 255) appends the int's decimal digits
                title += AsciiToU16(std::to_string(_stc.Size & 255).c_str());
                if ((_stc.Size >> 8) >= 32 && (_stc.Size >> 8) <= 127) {
                    title += AsciiToU16(std::to_string(_stc.Size >> 8).c_str());
                }
            }
        }

        title = TrimEnd(title);
    }
    _vtm->Title = ToUtf8(title);

    _vtm->Author = "";
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = _stc.Delay;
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

    _patMax = 0;
    _pos = 0;

    while (_pos <= Byte(data, _stc.PositionsPointer)) {
        _cPat.Numb = Byte(data, _stc.PositionsPointer + 1 + _pos * 2);
        _cPat.Trans = Byte(data, _stc.PositionsPointer + 2 + _pos * 2);

        j = _patMax;

        for (i = 0; i < _patMax; i++) {
            if ((_pats.at(i).Numb == _cPat.Numb) && (_pats.at(i).Trans == _cPat.Trans)) {
                j = i;
                break;
            }
        }

        if (j == _patMax) {
            _patMax++;
            _pats.at(j) = _cPat;
        }

        _vtm->Positions.Value.at(_pos) = j;
        _pos++;

        if (_vtm->Patterns.at(j) == nullptr) {
            k = 0;
            _vtm->Patterns[j] = std::make_unique<Pattern>();

            for (k = 0; k < 3; k++) {
                _skipCounter[k] = 0;
                _skip[k] = 0;
            }

            k = 0;
            n = _pats[j].Numb;

            while (Byte(data, _stc.PatternsPointer + k * 7) != n) {
                k++;

                if (_stc.PatternsPointer + k * 7 > static_cast<int>(data.size()))
                    return result;
            }
            // Move(STC.Index[STC.ST_PatternsPointer + k * 7 + 1], ChPtr, 6);
            for (int c = 0; c < 3; c++)
                _chPtr[c] = Word(data, _stc.PatternsPointer + k * 7 + 1 + c * 2);

            i = 0;
            quit = false;

            while ((i < MaxPatternLength) && !quit) {
                for (k = 0; k < 3; k++) {
                    _skipCounter[k]--;

                    if (_skipCounter[k] < 0) {
                        if ((k == 0) && (Byte(data, _chPtr[0]) == 255)) {
                            i--;
                            quit = true;
                            break;
                        }

                        PatternInterpreter(data, j, i, k, fSize);
                    }
                }

                i++;
            }

            _vtm->Patterns[j]->Length = i;
        }
    }

    _vtm->Positions.Length = _pos;

    for (i = 0; i < 16; i++) {
        j = Byte(data, _stc.OrnamentsPointer + 0x21 * i);

        if ((j > 0) && (j <= 15) && _isOrnament[j]) {
            _isOrnament[j] = false;
            _vtm->Ornaments[j] = std::make_unique<Ornament>();
            Ornament& orn = *_vtm->Ornaments[j];

            k = _orn2Sam[j] - 1;
            l = 0;
            n = 0;

            if (k >= 0) {
                while (Byte(data, 0x1B + 0x63 * n) != k) {
                    n++;

                    if (0x1B + 0x63 * n > static_cast<int>(data.size()))
                        return result;
                }

                l = Byte(data, 0x1B + 0x63 * n + 0x61);
            }

            if (l == 0) {
                orn.Loop = 0;
                orn.Length = 32;
            } else {
                orn.Loop = l - 1;

                if (orn.Loop > 31)
                    orn.Loop = 31;

                orn.Length = l + Byte(data, 0x1B + 0x63 * n + 0x62);

                if (orn.Length > 32)
                    orn.Length = 32;

                if (orn.Length == 0)
                    orn.Length++;

                if (orn.Loop >= orn.Length)
                    orn.Loop = orn.Length - 1;

                l = orn.Loop + 1;

                if (orn.Length < 32) {
                    orn.Length += 33 - l;
                    orn.Loop = 32;
                }
            }
            for (k = 0; k < 32; k++)
                orn.Offsets[k] = static_cast<int8_t>(Byte(data, _stc.OrnamentsPointer + 0x21 * i + 1 + k));

            for (k = 32; k < orn.Length; k++)
                orn.Offsets.at(k) = orn.Offsets.at(k + l - 33);
        }
    }

    for (i = 0; i < 16; i++) {
        j = Byte(data, 0x1B + 0x63 * i) + 1;

        if ((j > 0) && (j <= 16) && _isSample[j]) {
            _isSample[j] = false;
            _vtm->Samples[j] = std::make_unique<Sample>();
            Sample& sam = *_vtm->Samples[j];
            l = Byte(data, 0x1B + 0x63 * i + 0x61);

            if (l == 0) {
                sam.Length = 33;
                sam.Loop = 32;
            } else {
                sam.Loop = static_cast<uint8_t>(l - 1);

                if (sam.Loop > 31)
                    sam.Loop = 31;

                sam.Length = static_cast<uint8_t>(l + Byte(data, 0x1B + 0x63 * i + 0x62));

                if (sam.Length > 32)
                    sam.Length = 32;

                if (sam.Length == 0)
                    sam.Length++;

                if (sam.Loop >= sam.Length)
                    sam.Loop = static_cast<uint8_t>(sam.Length - 1);

                l = sam.Loop + 1;

                if (sam.Length < 32) {
                    sam.Length = static_cast<uint8_t>(sam.Length + static_cast<uint8_t>(33 - l));
                    sam.Loop = 32;
                }
            }
            const int base = 0x1B + 0x63 * i + 1;
            for (k = 0; k < 32; k++) {
                SampleTick& t = sam.Ticks[k];
                t = SampleTick();
                t.Mixer_Noise = (Byte(data, base + k * 3 + 1) & 128) == 0;

                if (t.Mixer_Noise)
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>(Byte(data, base + k * 3 + 1) & 0x1F);

                if ((t.Add_to_Envelope_or_Noise & 0x10) != 0)
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>(t.Add_to_Envelope_or_Noise | 0xF0);

                t.Mixer_Ton = (Byte(data, base + k * 3 + 1) & 64) == 0;
                t.Amplitude = static_cast<uint8_t>(Byte(data, base + k * 3) & 15);
                // C#: (short)(a + (b & 0xF0) << 4) is (short)((a + (b & 0xF0)) << 4)
                t.AddToTone = static_cast<int16_t>((Byte(data, base + k * 3 + 2) + (Byte(data, base + k * 3) & 0xF0)) << 4);

                if ((Byte(data, base + k * 3 + 1) & 0x20) == 0)
                    t.AddToTone = static_cast<int16_t>(-t.AddToTone);

                t.Envelope_Enabled = true;
            }

            if (l == 0) {
                sam.Ticks[32] = SampleTick();
            } else {
                for (k = 32; k < sam.Length; k++)
                    sam.Ticks.at(k) = sam.Ticks.at(k + l - 33);
            }
        }
    }

    return result;
}

void STC2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum, int fSize)
{
    uint8_t nt;
    Line& line = _vtm->Patterns[patNum]->Lines.at(lnNum);
    ChannelLine& cl = line.Channel[chNum];

    do {
        const uint8_t b = Byte(data, _chPtr[chNum]);

        if (b <= 0x5F) {
            nt = static_cast<uint8_t>(b + _cPat.Trans);

            if (nt > 0x5F)
                nt = 0x5F;

            cl.Note = static_cast<int8_t>(nt);
            _chPtr[chNum]++;
            break;
        } else if (b >= 0x60 && b <= 0x6F) {
            _cSam[chNum] = static_cast<uint8_t>(b - 0x5F);
            cl.Sample = _cSam[chNum];
            _isSample[_cSam[chNum]] = true;
        } else if (b >= 0x70 && b <= 0x7F) {
            _cOrn[chNum] = static_cast<uint8_t>(b - 0x70);
            cl.Ornament = _cOrn[chNum];
            cl.Envelope = 15;
            _isOrnament[_cOrn[chNum]] = true;
        } else if (b == 0x80) {
            cl.Note = -2;
            _chPtr[chNum]++;
            break;
        } else if (b == 0x81) {
            _chPtr[chNum]++;
            break;
        } else if (b == 0x82) {
            cl.Ornament = 0;
            cl.Envelope = 15;
        } else if (b >= 0x83 && b <= 0x8E) {
            cl.Envelope = static_cast<uint8_t>(b - 0x80);
            _chPtr[chNum]++;
            line.Envelope = Byte(data, _chPtr[chNum]);
            cl.Ornament = 0;
        } else {
            _skip[chNum] = static_cast<int8_t>(b - 0xA1);
        }

        _chPtr[chNum]++;
    } while (true);

    if ((_cOrn[chNum] > 0) && (_orn2Sam[_cOrn[chNum]] == 0)) {
        _orn2Sam[_cOrn[chNum]] = _cSam[chNum];
    }

    _skipCounter[chNum] = _skip[chNum];
}

} // namespace vt
