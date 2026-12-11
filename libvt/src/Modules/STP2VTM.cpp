// libvt: Sound Tracker Pro module import (port of LibVT/Modules/STP2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/STP2VTM.h"

#include "Modules/ModuleData.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"

#include <memory>
#include <string>

namespace vt {

using namespace moduledata;

STP STP::FromBytes(const std::vector<uint8_t>& data)
{
    STP r;
    r.Delay = ByteOr0(data, 0);
    r.PositionsPointer = WordOr0(data, 1);
    r.PatternsPointer = WordOr0(data, 3);
    r.OrnamentsPointer = WordOr0(data, 5);
    r.SamplesPointer = WordOr0(data, 7);
    r.Init_Id = ByteOr0(data, 9);
    return r;
}

bool STP2VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _stp = STP::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    int i, j, k;

    // Move(STP.Index[10], KsaId2[1], 28);
    const std::u16string ksaId2 = AsciiFromBytes(data, 10, 28);

    if (ksaId2 == AsciiToU16(std::string(VTModule::KsaId).c_str())) {
        // Move(STP.Index[38], _vtm.Title[1], 25);
        _vtm->Title = ToUtf8(TrimEnd(AsciiFromBytes(data, 38, 25)));
    } else {
        _vtm->Title = "";
    }

    _vtm->Author = "";
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = _stp.Delay;
    _vtm->Positions.Loop = Byte(data, _stp.PositionsPointer + 1);

    for (i = 0; i < 16; i++)
        _vtm->Ornaments[i] = nullptr;

    for (i = 1; i < 16; i++)
        _isOrnament[i] = false;

    for (i = 1; i < 32; i++)
        _vtm->Samples[i] = nullptr;

    for (i = 1; i < 16; i++)
        _isSample[i] = false;

    for (i = 0; i <= MaxPatternIndex; i++)
        _vtm->Patterns[i] = nullptr;

    for (k = 0; k < 3; k++)
        _gliss[k] = 0;

    _patMax = 0;
    _pos = 0;

    while (_pos < Byte(data, _stp.PositionsPointer)) {
        _cPat.Numb = Byte(data, _stp.PositionsPointer + 2 + _pos * 2) / 6;
        _cPat.Trans = Byte(data, _stp.PositionsPointer + 3 + _pos * 2);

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
            _vtm->Patterns[j] = std::make_unique<Pattern>();

            for (k = 0; k < 3; k++) {
                _skipCounter[k] = 0;
                _skip[k] = 0;
            }

            // Move(STP.Index[STP.STP_PatternsPointer + CPat.Numb * 6], ChPtr, 6);
            for (k = 0; k < 3; k++)
                _chPtr[k] = Word(data, _stp.PatternsPointer + _cPat.Numb * 6 + k * 2);

            i = 0;
            bool quit = false;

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
                i++;
            }

            _vtm->Patterns[j]->Length = i;
        } else {
            for (k = 0; k < 3; k++)
                _gliss[k] = 0;
        }
    }

    _vtm->Positions.Length = _pos;

    if (_vtm->Positions.Loop >= _pos)
        _vtm->Positions.Loop = _pos - 1;

    for (i = 1; i < 16; i++) {
        if (_isOrnament[i]) {
            _vtm->Ornaments[i] = std::make_unique<Ornament>();
            Ornament& orn = *_vtm->Ornaments[i];
            // j := WordPtr(@STP.Index[STP.STP_OrnamentsPointer + i * 2])^;
            j = Word(data, _stp.OrnamentsPointer + i * 2);
            orn.Loop = Byte(data, j);
            j++;
            orn.Length = Byte(data, j);

            for (k = 0; k < orn.Length; k++) {
                j++;
                orn.Offsets.at(k) = static_cast<int8_t>(Byte(data, j));
            }
        }
    }

    for (i = 1; i < 16; i++) {
        if (_isSample[i]) {
            // j := WordPtr(@STP.Index[STP.STP_SamplesPointer + (i - 1) * 2])^;
            j = Word(data, _stp.SamplesPointer + (i - 1) * 2);

            if ((Byte(data, j) != 255 && Byte(data, j) > MaxSampleLength - 1) || Byte(data, j + 1) > MaxSampleLength)
                continue;

            _vtm->Samples[i] = std::make_unique<Sample>();
            Sample& sam = *_vtm->Samples[i];
            sam.Loop = Byte(data, j);
            j++;
            sam.Length = Byte(data, j);
            j++;

            for (k = 0; k < sam.Length; k++) {
                SampleTick& t = sam.Ticks.at(k);
                t = SampleTick();
                // _vtm.Samples[i].Items[k].Add_to_Ton := WordPtr(@STP.Index[j + k * 4 + 2])^;
                t.AddToTone = static_cast<int16_t>(Word(data, j + k * 4 + 2));
                t.Amplitude = static_cast<uint8_t>(Byte(data, j + k * 4) & 15);
                t.Envelope_Enabled = (Byte(data, j + k * 4 + 1) & 1) != 0;
                t.Mixer_Ton = (Byte(data, j + k * 4) & 0x10) == 0;
                t.Mixer_Noise = (Byte(data, j + k * 4) & 0x80) == 0;

                if (t.Envelope_Enabled || t.Mixer_Noise) {
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>((Byte(data, j + k * 4 + 1) >> 1) & 31);

                    if ((t.Add_to_Envelope_or_Noise & 0x10) != 0)
                        t.Add_to_Envelope_or_Noise = static_cast<int8_t>(t.Add_to_Envelope_or_Noise | 0xF0);
                }
            }

            if (static_cast<int8_t>(sam.Loop) < 0) {
                sam.Loop = sam.Length;
                sam.Length++;
                sam.Ticks.at(sam.Loop) = SampleTick();
            }
        }
    }

    return result;
}

void STP2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    bool quit = false;
    bool stopGliss = false;
    uint8_t nt;
    int i;
    Line& line = _vtm->Patterns[patNum]->Lines.at(lnNum);
    ChannelLine& cl = line.Channel[chNum];
    AdditionalCommand& cmd = cl.AdditionalCommand;

    do {
        const uint8_t b = Byte(data, _chPtr[chNum]);

        if (b >= 0x1 && b <= 0x60) {
            nt = static_cast<uint8_t>(b - 1 + _cPat.Trans);

            if (nt > 0x5F)
                nt = 0x5F;

            cl.Note = static_cast<int8_t>(nt);

            if (!stopGliss) {
                i = _gliss[chNum];

                if ((i != 0) && (cmd.Number == 0)) {
                    cmd.Delay = 1;

                    if (i > 0) {
                        cmd.Number = 1;
                        cmd.Parameter = static_cast<uint8_t>(i);
                    } else {
                        cmd.Number = 2;
                        cmd.Parameter = static_cast<uint8_t>(-i);
                    }
                }
            } else {
                stopGliss = false;
                _gliss[chNum] = 0;
            }

            quit = true;
        } else if (b >= 0x61 && b <= 0x6F) {
            cl.Sample = static_cast<uint8_t>(b - 0x60);
            _isSample[cl.Sample] = true;
        } else if (b >= 0x70 && b <= 0x7F) {
            stopGliss = true;
            cl.Ornament = static_cast<uint8_t>(b - 0x70);
            cl.Envelope = 15;
            _isOrnament[cl.Ornament] = true;
        } else if (b >= 0x80 && b <= 0xBF) {
            _skip[chNum] = static_cast<int8_t>(b - 0x80);
        } else if (b >= 0xC0 && b <= 0xCF) {
            stopGliss = true;

            if (b != 0xC0) {
                if (b != 0xCF)
                    cl.Envelope = static_cast<uint8_t>(b - 0xC0);
                else
                    cl.Envelope = 7;

                _chPtr[chNum]++;
                line.Envelope = Byte(data, _chPtr[chNum]);
            } else {
                cl.Envelope = 15;
            }

            cl.Ornament = 0;
        } else if (b >= 0xD0 && b <= 0xDF) {
            cl.Note = -2;
            quit = true;
        } else if (b >= 0xE0 && b <= 0xEF) {
            quit = true;
        } else if (b == 0xF0) {
            _chPtr[chNum]++;

            i = static_cast<int8_t>(Byte(data, _chPtr[chNum]));

            if (i == 0) {
                stopGliss = true;
            } else {
                _gliss[chNum] = static_cast<int8_t>(i);

                cmd.Delay = 1;

                if (i >= 0) {
                    cmd.Number = 1;
                    cmd.Parameter = static_cast<uint8_t>(i);
                } else {
                    cmd.Number = 2;
                    cmd.Parameter = static_cast<uint8_t>(-i);
                }
            }
        } else if (b >= 0xF1) {
            cl.Volume = static_cast<int8_t>(256 - b);
        }

        _chPtr[chNum]++;
    } while (!quit);

    if (stopGliss && (_gliss[chNum] != 0)) {
        _gliss[chNum] = 0;

        if (cmd.Number == 0) {
            cmd.Number = 1;
            cmd.Delay = 0;
            cmd.Parameter = 0;
        }
    }

    _skipCounter[chNum] = _skip[chNum];
}

} // namespace vt
