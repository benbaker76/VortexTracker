// libvt: SQ-Tracker module import (port of LibVT/Modules/SQT2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/SQT2VTM.h"

#include "Modules/ModuleData.h"
#include "vt/VTM.h"

#include <memory>

namespace vt {

using namespace moduledata;

SQT SQT::FromBytes(const std::vector<uint8_t>& data)
{
    SQT r;
    r.Size = WordOr0(data, 0);
    r.SamplesPointer = WordOr0(data, 2);
    r.OrnamentsPointer = WordOr0(data, 4);
    r.PatternsPointer = WordOr0(data, 6);
    r.PositionsPointer = WordOr0(data, 8);
    r.LoopPointer = WordOr0(data, 10);
    return r;
}

namespace {

// C#: data >> 4 < 9 ? data >> 4 : -(data >> 4 - 9) - 1. The shift count of
// the second form is 4 - 9 = -5, which C# masks to 27.
int SqtTrans(uint8_t b)
{
    if (b >> 4 < 9)
        return b >> 4;
    return -CsShr(b, 4 - 9) - 1;
}

bool SameChannel(const SQTPat::Channel& a, const SQTPat::Channel& b)
{
    return a.PatChanNumber == b.PatChanNumber && a.EnableEffects == b.EnableEffects && a.Vol == b.Vol &&
           a.Trans == b.Trans;
}

} // namespace

bool SQT2VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _sqt = SQT::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    int i, j, k, l, lp, c, len;

    _vtm->Title = "";
    _vtm->Author = "";
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = 0;

    for (i = 0; i < 16; i++)
        _vtm->Ornaments[i] = nullptr;

    for (i = 1; i < 16; i++)
        _orn2Sam[i] = 0;

    for (i = 1; i < 32; i++)
        _orns[i] = -1;

    for (i = 1; i < 32; i++)
        _vtm->Samples[i] = nullptr;

    for (i = 1; i < 32; i++)
        _isSample[i] = false;

    for (i = 0; i <= MaxPatternIndex; i++) {
        _vtm->Patterns[i] = nullptr;
        _isPattern[i] = false;
    }

    _pos = 0;
    _patMax = 0;
    _nOrns = 0;

    _vtm->Positions.Loop = 0;

    while ((_pos < 256) && (Byte(data, _sqt.PositionsPointer + _pos * 7) != 0)) {
        const int pp = _sqt.PositionsPointer + _pos * 7;
        _cPat = SQTPat();

        if (pp == _sqt.LoopPointer)
            _vtm->Positions.Loop = _pos;

        _cPat.Chn[2].PatChanNumber = Byte(data, pp) & 0x7F;
        _cPat.Chn[1].PatChanNumber = Byte(data, pp + 2) & 0x7F;
        _cPat.Chn[0].PatChanNumber = Byte(data, pp + 4) & 0x7F;
        _cPat.Chn[2].EnableEffects = (Byte(data, pp) & 128) != 0;
        _cPat.Chn[1].EnableEffects = (Byte(data, pp + 2) & 128) != 0;
        _cPat.Chn[0].EnableEffects = (Byte(data, pp + 4) & 128) != 0;
        _cPat.Chn[2].Vol = Byte(data, pp + 1) & 15;
        _cPat.Chn[1].Vol = Byte(data, pp + 3) & 15;
        _cPat.Chn[0].Vol = Byte(data, pp + 5) & 15;

        _cPat.Chn[2].Trans = SqtTrans(Byte(data, pp + 1));
        _cPat.Chn[1].Trans = SqtTrans(Byte(data, pp + 3));
        _cPat.Chn[0].Trans = SqtTrans(Byte(data, pp + 5));

        _cDelay = Byte(data, pp + 6);

        if (_vtm->InitialDelay == 0)
            _vtm->InitialDelay = _cDelay;

        _cPat.Del = _cDelay;
        j = _patMax;

        for (c = 0; c < _patMax; c++) {
            const SQTPat& p = _pats.at(c);
            if (SameChannel(p.Chn[2], _cPat.Chn[2]) && SameChannel(p.Chn[1], _cPat.Chn[1]) &&
                SameChannel(p.Chn[0], _cPat.Chn[0]) && (p.Del == _cPat.Del)) {
                j = c;
                break;
            }
        }

        if (j == _patMax) {
            _patMax++;

            if (j < MaxPatternCount)
                _pats[j] = _cPat;
        }

        _vtm->Positions.Value[_pos] = j;
        _pos++;

        if ((j < MaxPatternCount) && !_isPattern[j]) {
            _isPattern[j] = true;
            _vtm->Patterns[j] = std::make_unique<Pattern>();
            Pattern& pat = *_vtm->Patterns[j];

            // move(SQT.Index[CPat.Chn[0].PatChanNumber * 2 + SQT.SQT_PatternsPointer], ChPtr[0], 2);
            // move(SQT.Index[CPat.Chn[1].PatChanNumber * 2 + SQT.SQT_PatternsPointer], ChPtr[1], 2);
            // move(SQT.Index[CPat.Chn[2].PatChanNumber * 2 + SQT.SQT_PatternsPointer], ChPtr[2], 2);
            _chPtr[0] = Word(data, _cPat.Chn[0].PatChanNumber * 2 + _sqt.PatternsPointer);
            _chPtr[1] = Word(data, _cPat.Chn[1].PatChanNumber * 2 + _sqt.PatternsPointer);
            _chPtr[2] = Word(data, _cPat.Chn[2].PatChanNumber * 2 + _sqt.PatternsPointer);

            c = Byte(data, _chPtr[2]);

            if (c > MaxPatternLength)
                c = MaxPatternLength;

            for (k = 0; k < 3; k++) {
                _chPtr[k]++;
                _envEn[k] = false;
                _prevSamp[k] = 0;
                _prevOrn[k] = 255;
                _prevNote[k] = 0;
                _ix21[k] = 0;
            }

            pat.Length = c;
            for (k = 0; k < 3; k++) {
                _cVol[k] = static_cast<uint8_t>(_cPat.Chn[k].Vol);
                pat.Lines[0].Channel[k].Volume = static_cast<int8_t>(15 - _cVol[k]);

                if (pat.Lines[0].Channel[k].Volume == 0)
                    pat.Lines[0].Channel[k].Volume++;
            }

            i = 0;
            k = 0;

            while (i < c) {
                for (k = 2; k >= 0; k--)
                    PatternInterpreter(data, j, i, k);

                i++;
            }

            if ((pat.Lines[0].Channel[0].AdditionalCommand.Number != 11) &&
                (pat.Lines[0].Channel[1].AdditionalCommand.Number != 11) &&
                (pat.Lines[0].Channel[2].AdditionalCommand.Number != 11)) {
                if (pat.Lines[0].Channel[0].AdditionalCommand.Number == 0)
                    k = 0;
                else if (pat.Lines[0].Channel[1].AdditionalCommand.Number == 0)
                    k = 1;
                else
                    k = 2;

                pat.Lines[0].Channel[k].AdditionalCommand.Number = 11;
                pat.Lines[0].Channel[k].AdditionalCommand.Parameter = static_cast<uint8_t>(_cPat.Del);
            }
        }
    }

    _vtm->Positions.Length = _pos;

    for (i = 1; i < 32; i++) {
        l = _orns[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Ornaments.size()))) {
            _vtm->Ornaments.at(l) = std::make_unique<Ornament>();
            Ornament& orn = *_vtm->Ornaments.at(l);

            // move(SQT.Index[SQT.SQT_OrnamentsPointer + i * 2], j, 2);
            j = Word(data, _sqt.OrnamentsPointer + i * 2);

            lp = Byte(data, j);
            j++;

            if (lp > 32)
                lp = 32;

            if (lp < 32) {
                len = lp + Byte(data, j);

                if (len > 32)
                    len = 32;

                if (len < 32) {
                    orn.Loop = 32;
                    orn.Length = 32 + len - lp;
                } else {
                    orn.Loop = lp;
                    orn.Length = 32;
                }
            } else {
                len = 32;
                k = _orn2Sam.at(l);

                if (k > 0) {
                    // c := WordPtr(@SQT.Index[SQT.SQT_SamplesPointer + k * 2])^;
                    c = Word(data, _sqt.SamplesPointer + k * 2);
                    lp = Byte(data, c);

                    c++;

                    if (lp > 32)
                        lp = 32;

                    len = lp + Byte(data, c);

                    if (len > 32)
                        len = 32;
                }
                if (lp < 32) {
                    if (len < 32) {
                        orn.Loop = 32;
                        orn.Length = 32 + len - lp;
                    } else {
                        orn.Loop = lp;
                        orn.Length = 32;
                    }
                } else {
                    orn.Loop = 31;
                    orn.Length = 32;
                }
            }

            j++;

            for (k = 0; k < 32; k++)
                orn.Offsets[k] = static_cast<int8_t>(Byte(data, j + k));

            for (k = 32; k < orn.Length; k++)
                orn.Offsets.at(k) = orn.Offsets.at(k - 32 + lp);
        }
    }

    for (i = 1; i < 32; i++) {
        if (_isSample[i]) {
            _vtm->Samples[i] = std::make_unique<Sample>();
            Sample& sam = *_vtm->Samples[i];
            // j := WordPtr(@SQT.Index[SQT.SQT_SamplesPointer + i * 2])^;
            j = Word(data, _sqt.SamplesPointer + i * 2);
            lp = Byte(data, j);

            j++;

            if (lp > 32)
                lp = 32;

            if (lp < 32) {
                len = lp + Byte(data, j);

                if (len > 32)
                    len = 32;

                if (len != 32) {
                    sam.Loop = 32;
                    sam.Length = static_cast<uint8_t>(32 + len - lp);
                } else {
                    sam.Loop = static_cast<uint8_t>(lp);
                    sam.Length = 32;
                }
            } else {
                sam.Loop = 32;
                sam.Length = 33;
            }

            j++;

            for (k = 0; k < 32; k++) {
                SampleTick& t = sam.Ticks[k];
                t = SampleTick();
                t.Amplitude = static_cast<uint8_t>(Byte(data, j + k * 3) & 15);

                if (t.Amplitude == 0)
                    t.Envelope_Enabled = true;

                t.Mixer_Noise = (Byte(data, j + k * 3 + 1) & 32) != 0;
                t.Mixer_Ton = (Byte(data, j + k * 3 + 1) & 64) != 0;

                if (t.Mixer_Noise) {
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>((Byte(data, j + k * 3) & 0xF0) >> 3);

                    if ((Byte(data, j + k * 3 + 1) & 128) != 0)
                        t.Add_to_Envelope_or_Noise++;

                    if ((t.Add_to_Envelope_or_Noise & 0x10) != 0)
                        t.Add_to_Envelope_or_Noise = static_cast<int8_t>(t.Add_to_Envelope_or_Noise | 0xF0);
                }
                // C#: (d & 15) << 8 + e: the shift count is 8 + e
                if ((Byte(data, j + k * 3 + 1) & 16) != 0)
                    t.AddToTone = static_cast<int16_t>(CsShl(Byte(data, j + k * 3 + 1) & 15, 8 + Byte(data, j + k * 3 + 2)));
                else
                    t.AddToTone = static_cast<int16_t>(-CsShl(Byte(data, j + k * 3 + 1) & 15, 8 + Byte(data, j + k * 3 + 2)));
            }

            if (lp == 32) {
                sam.Ticks[32] = SampleTick();
            } else {
                for (k = 32; k < sam.Length; k++)
                    sam.Ticks.at(k) = sam.Ticks.at(k - 32 + lp);
            }
        }
    }

    return result;
}

void SQT2VTM::Call_LC1D1(const std::vector<uint8_t>& data, uint8_t a, int patNum, int lnNum, int chNum)
{
    _ptr++;

    if (_b6ix0[chNum]) {
        _chPtr[chNum] = static_cast<uint16_t>(_ptr + 1);
        _b6ix0[chNum] = false;
    }

    Line& line = _vtm->Patterns[patNum]->Lines.at(lnNum);
    ChannelLine& cl = line.Channel[chNum];

    switch (a - 1) {
    case 0:
        if (_cPat.Chn[chNum].EnableEffects) {
            _cVol[chNum] = static_cast<uint8_t>(Byte(data, _ptr) & 15);
            cl.Volume = static_cast<int8_t>(15 - _cVol[chNum]);

            if (cl.Volume == 0)
                cl.Volume = 1;
        }
        break;
    case 1:
        if (_cPat.Chn[chNum].EnableEffects) {
            _cVol[chNum] = static_cast<uint8_t>((_cVol[chNum] + Byte(data, _ptr)) & 15);
            cl.Volume = static_cast<int8_t>(15 - _cVol[chNum]);

            if (cl.Volume == 0)
                cl.Volume = 1;
        }
        break;
    case 2:
        if (_cPat.Chn[chNum].EnableEffects) {
            for (int c = 0; c < 3; c++) {
                _cVol[c] = static_cast<uint8_t>(Byte(data, _ptr) & 15);

                line.Channel[c].Volume = static_cast<int8_t>(15 - _cVol[c]);

                if (line.Channel[c].Volume == 0)
                    line.Channel[c].Volume = 1;
            }
        }
        break;
    case 3:
        if (_cPat.Chn[chNum].EnableEffects) {
            for (int c = 0; c < 3; c++) {
                _cVol[c] = static_cast<uint8_t>((_cVol[c] + Byte(data, _ptr)) & 15);

                line.Channel[c].Volume = static_cast<int8_t>(15 - _cVol[c]);

                if (line.Channel[c].Volume == 0)
                    line.Channel[c].Volume = 1;
            }
        }
        break;
    case 4:
        if (_cPat.Chn[chNum].EnableEffects) {
            cl.AdditionalCommand.Number = 11;

            _cDelay = static_cast<uint8_t>(Byte(data, _ptr) & 31);

            if (_cDelay == 0)
                _cDelay = 32;

            cl.AdditionalCommand.Parameter = _cDelay;
        }
        break;
    case 5:
        if (_cPat.Chn[chNum].EnableEffects) {
            cl.AdditionalCommand.Number = 11;

            _cDelay = static_cast<uint8_t>((_cDelay + Byte(data, _ptr)) & 31);

            if (_cDelay == 0)
                _cDelay = 32;

            cl.AdditionalCommand.Parameter = _cDelay;
        }
        break;
    case 6:
        cl.AdditionalCommand.Delay = 1;
        cl.AdditionalCommand.Number = 2;
        cl.AdditionalCommand.Parameter = Byte(data, _ptr);
        break;
    case 7:
        cl.AdditionalCommand.Delay = 1;
        cl.AdditionalCommand.Number = 1;
        cl.AdditionalCommand.Parameter = Byte(data, _ptr);
        break;
    default:
        _envEn[chNum] = true;
        _envT = static_cast<uint8_t>((a - 1) & 15);

        if (_envT == 15)
            _envT = 7;

        cl.Envelope = _envT;

        if (_prevOrn[chNum] != 255)
            cl.Ornament = _prevOrn[chNum];

        _envP = Byte(data, _ptr);

        line.Envelope = _envP;
        break;
    }
}

void SQT2VTM::Call_LC2A8(const std::vector<uint8_t>& data, uint8_t a, int patNum, int lnNum, int chNum)
{
    ChannelLine& cl = _vtm->Patterns[patNum]->Lines.at(lnNum).Channel[chNum];

    if (_envEn[chNum] || (_prevOrn[chNum] != 0)) {
        _sampleSet = true;
        _prOrn = _prevOrn[chNum];
        _prevOrn[chNum] = 0;
        _envEn[chNum] = false;

        cl.Envelope = 15;
        cl.Ornament = 0;
    }

    if ((a > 0) && (a <= 31))
        _isSample[a] = true;

    if (_prevSamp[chNum] != a) {
        _prevSamp[chNum] = a;
        cl.Sample = a;
    }

    if (a != 0)
        cl.Note = static_cast<int8_t>(_prevNote[chNum]);
}

void SQT2VTM::Call_LC2D9(const std::vector<uint8_t>& data, uint8_t a, int patNum, int lnNum, int chNum)
{
    int orn;

    if (a == 0)
        return;

    orn = _orns.at(a);

    if (orn < 0) {
        if (_nOrns >= 15)
            return;

        _nOrns++;
        orn = _nOrns;
        _orns.at(a) = orn;
    }

    Line& line = _vtm->Patterns[patNum]->Lines.at(lnNum);
    ChannelLine& cl = line.Channel[chNum];

    if (_sampleSet) {
        _prevOrn[chNum] = static_cast<uint8_t>(_prOrn);

        if (!_envEn[chNum])
            cl.Envelope = 0;
    }

    if (_envEn[chNum] || (_prevOrn[chNum] != orn)) {
        _prevOrn[chNum] = static_cast<uint8_t>(orn);

        if (_envEn[chNum]) {
            cl.Envelope = _envT;
            line.Envelope = _envP;
        } else {
            cl.Envelope = 15;
        }

        cl.Ornament = static_cast<uint8_t>(orn);
    }
}

void SQT2VTM::Call_LC283(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    if (Byte(data, _ptr) <= 0x7F) {
        Call_LC1D1(data, Byte(data, _ptr), patNum, lnNum, chNum);
    } else {
        if (((Byte(data, _ptr) >> 1) & 31) != 0)
            Call_LC2A8(data, static_cast<uint8_t>((Byte(data, _ptr) >> 1) & 31), patNum, lnNum, chNum);

        if ((Byte(data, _ptr) & 64) != 0) {
            _temp = Byte(data, _ptr + 1) >> 4;

            if ((Byte(data, _ptr) & 1) != 0)
                _temp = _temp | 16;

            if (_temp != 0)
                Call_LC2D9(data, static_cast<uint8_t>(_temp), patNum, lnNum, chNum);

            _ptr++;

            if ((Byte(data, _ptr) & 15) != 0)
                Call_LC1D1(data, static_cast<uint8_t>(Byte(data, _ptr) & 15), patNum, lnNum, chNum);
        }
    }

    _ptr++;
}

void SQT2VTM::Call_LC191(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    _ptr = _ix27[chNum];
    _b6ix0[chNum] = false;

    if (Byte(data, _ptr) <= 0x7F) {
        _ptr++;
        Call_LC283(data, patNum, lnNum, chNum);
    } else {
        Call_LC2A8(data, static_cast<uint8_t>(Byte(data, _ptr) & 31), patNum, lnNum, chNum);
    }
}

void SQT2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    uint8_t nt;

    _sampleSet = false;

    if (_ix21[chNum] != 0) {
        _ix21[chNum]--;

        if (_b7ix0[chNum])
            Call_LC191(data, patNum, lnNum, chNum);

        if ((_prevOrn[chNum] > 0) && (_prevOrn[chNum] != 255) && (_orn2Sam.at(_prevOrn[chNum]) == 0))
            _orn2Sam.at(_prevOrn[chNum]) = _prevSamp[chNum];

        return;
    }

    _ptr = _chPtr[chNum];
    _b7ix0[chNum] = false;
    _b6ix0[chNum] = true;

    ChannelLine& cl = _vtm->Patterns[patNum]->Lines.at(lnNum).Channel[chNum];

    // C#: do { ... break; } while (true), every branch breaks; a byte that
    // matches no range cannot occur (0x00..0xFF are all covered).
    do {
        const uint8_t b = Byte(data, _ptr);

        if (b <= 0x5F) {
            nt = static_cast<uint8_t>(b + _cPat.Chn[chNum].Trans + 2);

            if (nt > 0x5F)
                nt = 0x5F;

            cl.Note = static_cast<int8_t>(nt);
            _prevNote[chNum] = nt;
            _ix27[chNum] = _ptr;

            _ptr++;

            Call_LC283(data, patNum, lnNum, chNum);

            if (_b6ix0[chNum])
                _chPtr[chNum] = _ptr;

            break;
        } else if (b >= 0x60 && b <= 0x6E) {
            Call_LC1D1(data, static_cast<uint8_t>(b - 0x60), patNum, lnNum, chNum);
            break;
        } else if (b == 0x6F) {
            cl.Note = -2;
            _chPtr[chNum] = static_cast<uint16_t>(_ptr + 1);
            break;
        } else if (b >= 0x70 && b <= 0x7F) {
            cl.Note = -2;
            Call_LC1D1(data, static_cast<uint8_t>(b - 0x6F), patNum, lnNum, chNum);
            break;
        } else if (b >= 0x80 && b <= 0x9F) {
            _chPtr[chNum] = static_cast<uint16_t>(_ptr + 1);

            if ((b & 16) == 0)
                _prevNote[chNum] = static_cast<uint8_t>(_prevNote[chNum] + static_cast<uint8_t>(b & 15));
            else
                _prevNote[chNum] = static_cast<uint8_t>(_prevNote[chNum] - static_cast<uint8_t>(b & 15));

            if (_prevNote[chNum] > 0x5F)
                _prevNote[chNum] = 0x5F;

            cl.Note = static_cast<int8_t>(_prevNote[chNum]);

            Call_LC191(data, patNum, lnNum, chNum);
            break;
        } else if (b >= 0xA0 && b <= 0xBF) {
            _chPtr[chNum] = static_cast<uint16_t>(_ptr + 1);
            _ix21[chNum] = static_cast<uint8_t>(b & 15);
            if ((b & 16) == 0)
                break;

            if (_ix21[chNum] != 0)
                _b7ix0[chNum] = true;

            Call_LC191(data, patNum, lnNum, chNum);
            break;
        } else {
            _chPtr[chNum] = static_cast<uint16_t>(_ptr + 1);
            _ix27[chNum] = _ptr;

            Call_LC2A8(data, static_cast<uint8_t>(b & 31), patNum, lnNum, chNum);
            break;
        }
    } while (true);

    if ((_prevOrn[chNum] > 0) && (_prevOrn[chNum] != 255) && (_orn2Sam.at(_prevOrn[chNum]) == 0))
        _orn2Sam.at(_prevOrn[chNum]) = _prevSamp[chNum];
}

} // namespace vt
