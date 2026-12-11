// libvt: ASC Sound Master module import (port of LibVT/Modules/ASC2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/ASC2VTM.h"

#include "Modules/ModuleData.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"

#include <memory>

namespace vt {

using namespace moduledata;

ASC0 ASC0::FromBytes(const std::vector<uint8_t>& data)
{
    ASC0 r;
    r.Delay = ByteOr0(data, 0);
    r.PatternsPointers = WordOr0(data, 1);
    r.SamplesPointers = WordOr0(data, 3);
    r.OrnamentsPointers = WordOr0(data, 5);
    r.NumberOfPositions = ByteOr0(data, 7);
    return r;
}

ASC1 ASC1::FromBytes(const std::vector<uint8_t>& data)
{
    ASC1 r;
    r.Delay = ByteOr0(data, 0);
    r.LoopingPosition = ByteOr0(data, 1);
    r.PatternsPointers = WordOr0(data, 2);
    r.SamplesPointers = WordOr0(data, 4);
    r.OrnamentsPointers = WordOr0(data, 6);
    r.NumberOfPositions = ByteOr0(data, 8);
    return r;
}

bool ASC2VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _asc = ASC1::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    bool quit = false;
    int i, j, k, l, jl, nb, ns, n, tmp, zo;

    if (_asc.PatternsPointers - _asc.NumberOfPositions == 72) {
        // Move(ASC.Index[ASC.ASC1_PatternsPointers - 44], _vtm.Title[1], 20);
        // Move(ASC.Index[ASC.ASC1_PatternsPointers - 20], _vtm.Author[1], 20);
        _vtm->Title = ToUtf8(TrimEnd(CharsFromBytes(data, _asc.PatternsPointers - 44, 20)));
        _vtm->Author = ToUtf8(TrimEnd(CharsFromBytes(data, _asc.PatternsPointers - 20, 20)));
    } else {
        _vtm->Title = "";
        _vtm->Author = "";
    }
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = _asc.Delay;
    _cDelay = _asc.Delay;
    _vtm->Positions.Loop = _asc.LoopingPosition;

    for (i = 0; i < 256; i++)
        _vtm->Positions.Value[i] = 0;

    for (i = 0; i < 16; i++)
        _vtm->Ornaments[i] = nullptr;

    for (i = 1; i < 32; i++)
        _vtm->Samples[i] = nullptr;

    for (i = 0; i <= MaxPatternIndex; i++)
        _vtm->Patterns[i] = nullptr;

    for (i = 0; i < 32; i++)
        _orns[i] = -1;

    for (i = 0; i < 32; i++)
        _sams[i] = -1;

    for (k = 0; k < 3; k++) {
        _tsCnt[k] = 0;
        _ts[k] = 0;
        _volumeCounter[k] = 0;
        _prevNote[k] = 0;
        _vol[k] = 0;
        _prevVol[k] = 0;
    }

    _envT = 0;
    _nOrns = 0;
    _nSams = 0;
    _pos = 0;

    while (_pos < _asc.NumberOfPositions) {
        j = Byte(data, _pos + 9);
        _vtm->Positions.Value[_pos] = j;
        _pos++;

        if (_vtm->Patterns[j] == nullptr) {
            _vtm->Patterns[j] = std::make_unique<Pattern>();
            Pattern& pat = *_vtm->Patterns[j];

            for (k = 0; k < 3; k++) {
                _envEn[k] = false;
                _patVol[k] = 0;
                _prevOrn[k] = 0;
                _skipCounter[k] = 0;
                _skip[k] = 0;
            }
            // Move(WordPtr(@ASC.Index[ASC.ASC1_PatternsPointers + 6 * j]) ^, ChPtr, 6);
            // Inc(ChPtr[0..2], ASC.ASC1_PatternsPointers);
            for (k = 0; k < 3; k++) {
                _chPtr[k] = Word(data, _asc.PatternsPointers + 6 * j + k * 2);
                _chPtr[k] = static_cast<uint16_t>(_chPtr[k] + _asc.PatternsPointers);
            }

            ns = 0;
            i = 0;
            quit = false;

            while ((i < MaxPatternLength) && !quit) {
                if (_cDelay == 0)
                    _cDelay = 256;

                for (k = 0; k < 3; k++) {
                    if (_volumeCounter[k] != 0) {
                        if (_volumeCounter[k] > 0) {
                            n = (_cDelay + _vCDop[k]) / _volumeCounter[k];
                            _vCDop[k] = (_cDelay + _vCDop[k]) % _volumeCounter[k];
                            n += _prevVol[k];

                            if (n > 15)
                                n = 15;

                            if (n != _prevVol[k]) {
                                pat.Lines[i].Channel[k].Volume = static_cast<int8_t>(n);
                                _prevVol[k] = static_cast<int8_t>(n);
                            }
                        } else {
                            n = (_cDelay + _vCDop[k]) / -_volumeCounter[k];
                            _vCDop[k] = (_cDelay + _vCDop[k]) % -_volumeCounter[k];
                            n = _prevVol[k] - n;

                            if (n < 0)
                                n = 0;

                            if (n != _prevVol[k]) {
                                pat.Lines[i].Channel[k].Volume = static_cast<int8_t>(n);

                                if (n != 0)
                                    _prevVol[k] = static_cast<int8_t>(n);
                            }
                        }
                    }
                }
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

                    for (l = 0; l < _cDelay; l++) {
                        if (_tsCnt[k] != 0) {
                            if (_tsCnt[k] > 0)
                                _tsCnt[k]--;

                            _ts[k] = static_cast<int16_t>(_ts[k] - _tsAdd[k]);
                        }
                    }
                }

                // i is -1 when the pattern ends on its first line: C# threw
                // IndexOutOfRangeException here.
                pat.Lines.at(i).Noise = static_cast<uint8_t>(ns);
                i++;
            }

            pat.Length = i;
        }
    }

    _vtm->Positions.Length = _pos;

    if (_vtm->Positions.Loop >= _pos)
        _vtm->Positions.Loop = _pos - 1;

    zo = 0;

    for (i = 0; i < 32; i++) {
        l = _orns[i];
        if ((l > 0) && (l <= static_cast<int>(_vtm->Ornaments.size()))) {
            // j := WordPtr(@ASC.Index[i * 2 + ASC.ASC1_OrnamentsPointers]) ^ + ASC.ASC1_OrnamentsPointers;
            j = Word(data, i * 2 + _asc.OrnamentsPointers) + _asc.OrnamentsPointers;
            jl = j;
            k = nb = n = 0;

            do {
                j = jl;
                do {
                    tmp = n;
                    n += static_cast<int8_t>(Byte(data, j + 1));

                    if ((n < -0x55) || (n > 0x55))
                        break;

                    if (static_cast<int8_t>(Byte(data, j)) < 0) {
                        nb = tmp;
                        jl = j;
                    }

                    k++;
                    j += 2;

                    if (k == MaxOrnamentLength)
                        break;
                } while ((Byte(data, j - 2) & 64) == 0);
            } while ((k != MaxOrnamentLength) && (n != nb) && (n >= -0x55) && (n <= 0x55));

            if ((k == 1) && (n == 0)) {
                zo = l;
                _orns[i] = -1;
                break;
            }
        }
    }

    if (zo == 0) {
        if (_nOrns == 16) {
            for (i = 0; i < 32; i++) {
                if (_orns[i] == 16) {
                    _orns[i] = -1;
                    break;
                }
            }

            for (i = 0; i <= MaxPatternIndex; i++) {
                if (_vtm->Patterns[i] != nullptr) {
                    Pattern& pat = *_vtm->Patterns[i];
                    for (j = 0; j < pat.Length; j++) {
                        for (k = 0; k < 3; k++) {
                            if (pat.Lines.at(j).Channel[k].Ornament == 16)
                                pat.Lines.at(j).Channel[k].Ornament = 0;
                        }
                    }
                }
            }
        }
    } else {
        for (i = 0; i < 32; i++) {
            if (_orns[i] > zo)
                _orns[i]--;
        }

        for (i = 0; i <= MaxPatternIndex; i++) {
            if (_vtm->Patterns[i] != nullptr) {
                Pattern& pat = *_vtm->Patterns[i];
                for (j = 0; j < pat.Length; j++) {
                    for (k = 0; k < 3; k++) {
                        ChannelLine& cl = pat.Lines.at(j).Channel[k];
                        if (cl.Ornament > zo)
                            cl.Ornament--;
                        else if (cl.Ornament == zo)
                            cl.Ornament = 0;
                    }
                }
            }
        }
    }

    for (i = 0; i < 32; i++) {
        l = _orns[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Ornaments.size()))) {
            _vtm->Ornaments.at(l) = std::make_unique<Ornament>();
            Ornament& orn = *_vtm->Ornaments.at(l);
            orn.Loop = 0;
            // j := WordPtr(@ASC.Index[i * 2 + ASC.ASC1_OrnamentsPointers]) ^ + ASC.ASC1_OrnamentsPointers;
            j = Word(data, i * 2 + _asc.OrnamentsPointers) + _asc.OrnamentsPointers;
            jl = j;
            k = nb = n = 0;

            do {
                j = jl;

                do {
                    tmp = n;
                    n += static_cast<int8_t>(Byte(data, j + 1));

                    if ((n < -0x55) || (n > 0x55))
                        break;

                    if (static_cast<int8_t>(Byte(data, j)) < 0) {
                        orn.Loop = k;
                        nb = tmp;
                        jl = j;
                    }

                    k++;

                    orn.Offsets.at(k - 1) = static_cast<int8_t>(n);
                    j += 2;

                    if (k == MaxOrnamentLength)
                        break;

                } while ((Byte(data, j - 2) & 64) == 0);
            } while ((k != MaxOrnamentLength) && (n != nb) && (n >= -0x55) && (n <= 0x55));

            orn.Length = k;
        }
    }

    for (i = 0; i < 32; i++) {
        l = _sams[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Samples.size()))) {
            _vtm->Samples.at(l) = std::make_unique<Sample>();
            Sample& sam = *_vtm->Samples.at(l);
            sam.Loop = 0;
            // j := WordPtr(@ASC.Index[i * 2 + ASC.ASC1_SamplesPointers])^ + ASC.ASC1_SamplesPointers;
            j = Word(data, i * 2 + _asc.SamplesPointers) + _asc.SamplesPointers;
            k = 0;

            do {
                if (static_cast<int8_t>(Byte(data, j)) < 0)
                    sam.Loop = static_cast<uint8_t>(k);

                SampleTick& t = sam.Ticks.at(k);
                t = SampleTick();
                t.Ton_Accumulation = true;
                t.AddToTone = static_cast<int8_t>(Byte(data, j + 1));
                t.Mixer_Ton = (Byte(data, j + 2) & 1) == 0;
                t.Mixer_Noise = (Byte(data, j + 2) & 8) == 0;
                t.Envelope_Enabled = (Byte(data, j + 2) & 6) == 2;

                if ((Byte(data, j + 2) & 6) == 4) {
                    t.Amplitude_Sliding = true;
                    t.Amplitude_Slide_Up = false;
                } else if ((Byte(data, j + 2) & 6) == 6) {
                    t.Amplitude_Sliding = true;
                    t.Amplitude_Slide_Up = true;
                }

                t.Amplitude = static_cast<uint8_t>(Byte(data, j + 2) >> 4);
                t.Envelope_or_Noise_Accumulation = true;

                if (t.Envelope_Enabled || t.Mixer_Noise)
                    t.Add_to_Envelope_or_Noise = static_cast<int8_t>((Byte(data, j) << 3) / 8);

                k++;
                j += 3;

                if (k == MaxSampleLength)
                    break;
            } while ((Byte(data, j - 3) & (64 + 32)) == 0);

            if (((Byte(data, j - 3) & (64 + 32)) == 32) && (k < MaxSampleLength)) {
                sam.Loop = static_cast<uint8_t>(k);
                k++;
                sam.Ticks.at(k - 1) = SampleTick();
            }

            sam.Length = static_cast<uint8_t>(k);
        }
    }

    return result;
}

void ASC2VTM::PatternInterpreter_CalcSlide(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    int16_t deltaTon;
    AdditionalCommand& cmd = _vtm->Patterns[patNum]->Lines.at(lnNum).Channel[chNum].AdditionalCommand;

    cmd.Number = 3;
    _chPtr[chNum]++;

    const uint8_t next = Byte(data, _chPtr[chNum] + 1);
    if (next < 0x56)
        deltaTon = static_cast<int16_t>(
            (VTModule::PT3NoteTable_ST.at(_prevNote[chNum]) - VTModule::PT3NoteTable_ST.at(next)) * 16);
    else
        deltaTon = 0;

    if (VTModule::FeaturesLevel >= vt::FeaturesLevel::VTII_PT36)
        deltaTon = static_cast<int16_t>(deltaTon + _ts[chNum]);

    const int d = Byte(data, _chPtr[chNum]);
    _tsAdd[chNum] = static_cast<int16_t>(CsDiv(deltaTon, d));
    _ts[chNum] = static_cast<int16_t>(deltaTon - CsMod(deltaTon, d));
    _tsCnt[chNum] = static_cast<int8_t>(d);

    deltaTon = static_cast<int16_t>(deltaTon / 16);

    if (deltaTon < 0)
        deltaTon = static_cast<int16_t>(-deltaTon);

    if (deltaTon != 0) {
        int i = deltaTon / d;  // d != 0 here (CsDiv above threw otherwise)

        if (i > 255)
            i = 255;

        if (i > 0) {
            cmd.Delay = 1;
            cmd.Parameter = static_cast<uint8_t>(i);
        } else {
            i = d / deltaTon;

            if (i > 15)
                i = 15;

            cmd.Delay = static_cast<uint8_t>(i);
            cmd.Parameter = 1;
        }
    } else {
        cmd.Delay = 15;
        cmd.Parameter = 1;
    }
}

void ASC2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    bool initializationOfSampleDisabled = false;
    int i, a;
    Line& line = _vtm->Patterns[patNum]->Lines.at(lnNum);
    ChannelLine& cl = line.Channel[chNum];

    _tsCnt[chNum] = 0;
    _volumeCounter[chNum] = 0;

    do {
        const uint8_t b = Byte(data, _chPtr[chNum]);

        if (b <= 0x55) {
            _prevNote[chNum] = static_cast<int8_t>(b);
            cl.Note = _prevNote[chNum];
            _chPtr[chNum]++;

            if (_tsCnt[chNum] <= 0)
                _ts[chNum] = 0;

            if (_envEn[chNum]) {
                cl.Envelope = static_cast<uint8_t>(_envT);
                line.Envelope = Byte(data, _chPtr[chNum]);
                cl.Ornament = static_cast<uint8_t>(_prevOrn[chNum]);
                _chPtr[chNum]++;
            }

            if (!initializationOfSampleDisabled) {
                if (_vol[chNum] != _prevVol[chNum]) {
                    cl.Volume = _vol[chNum];
                    _patVol[chNum] = _vol[chNum];
                    _prevVol[chNum] = _vol[chNum];
                }
            }
            break;
        } else if (b >= 0x56 && b <= 0x5D) {
            _chPtr[chNum]++;
            break;
        } else if (b == 0x5E) {
            cl.Note = -2;
            _chPtr[chNum]++;
            break;
        } else if (b == 0x5F) {
            cl.Note = -2;
            _chPtr[chNum]++;
            break;
        } else if (b >= 0x60 && b <= 0x9F) {
            _skip[chNum] = static_cast<int8_t>(b - 0x60);
        } else if (b >= 0xA0 && b <= 0xBF) {
            a = b - 0xA0;
            i = _sams[a];

            if (i < 0) {
                if (_nSams < 31) {
                    _nSams++;
                    i = _nSams;
                    _sams[a] = i;
                }
            }

            if (i < 0)
                i = 0;

            cl.Sample = static_cast<uint8_t>(i);
        } else if (b >= 0xC0 && b <= 0xDF) {
            a = b - 0xC0;
            i = _orns[a];

            if (i < 0) {
                if (_nOrns < 16) {
                    _nOrns++;
                    i = _nOrns;
                    _orns[a] = i;
                }
            }

            if (i < 0)
                i = 0;

            _prevOrn[chNum] = static_cast<int8_t>(i);
            cl.Ornament = static_cast<uint8_t>(i);

            if (cl.Envelope == 0)
                cl.Envelope = 15;
        } else if (b == 0xE0) {
            if (_patVol[chNum] != 15) {
                cl.Volume = 15;
                _patVol[chNum] = 15;
            }
            _vol[chNum] = 15;
            _prevVol[chNum] = 15;
            _envEn[chNum] = true;
        } else if (b >= 0xE1 && b <= 0xEF) {
            i = b - 0xE0;
            if (_patVol[chNum] != i) {
                cl.Volume = static_cast<int8_t>(i);
                _patVol[chNum] = static_cast<int8_t>(i);
            }
            _vol[chNum] = static_cast<int8_t>(i);
            _prevVol[chNum] = static_cast<int8_t>(i);
            if (_envEn[chNum]) {
                cl.Envelope = 15;
                cl.Ornament = static_cast<uint8_t>(_prevOrn[chNum]);
                _envEn[chNum] = false;
            }
        } else if (b == 0xF0) {
            _chPtr[chNum]++;
            _ns = Byte(data, _chPtr[chNum]);
        } else if (b == 0xF1) {
            initializationOfSampleDisabled = true;
        } else if (b == 0xF2) {
            // do nothing
        } else if (b == 0xF3) {
            initializationOfSampleDisabled = true;
        } else if (b == 0xF4) {
            _chPtr[chNum]++;
            cl.AdditionalCommand.Number = 11;
            cl.AdditionalCommand.Parameter = Byte(data, _chPtr[chNum]);
        } else if (b == 0xF5) {
            _chPtr[chNum]++;
            cl.AdditionalCommand.Number = 2;
            cl.AdditionalCommand.Delay = 1;
            _tsAdd[chNum] = static_cast<int16_t>(Byte(data, _chPtr[chNum]) * 16);
            _tsCnt[chNum] = -1;
            cl.AdditionalCommand.Parameter = Byte(data, _chPtr[chNum]);
        } else if (b == 0xF6) {
            _chPtr[chNum]++;
            cl.AdditionalCommand.Number = 1;
            cl.AdditionalCommand.Delay = 1;
            _tsAdd[chNum] = static_cast<int16_t>(-Byte(data, _chPtr[chNum]) * 16);
            _tsCnt[chNum] = -1;
            cl.AdditionalCommand.Parameter = Byte(data, _chPtr[chNum]);
        } else if (b == 0xF7) {
            initializationOfSampleDisabled = true;
            PatternInterpreter_CalcSlide(data, patNum, lnNum, chNum);
            break;
        } else if (b == 0xF8) {
            _envT = 8;
        } else if (b == 0xF9) {
            PatternInterpreter_CalcSlide(data, patNum, lnNum, chNum);
            break;
        } else if (b == 0xFA) {
            _envT = 10;
        } else if (b == 0xFB) {
            _chPtr[chNum]++;
            _volumeCounter[chNum] = Byte(data, _chPtr[chNum]);
            if ((_volumeCounter[chNum] & 32) != 0) {
                _volumeCounter[chNum] = static_cast<int8_t>(static_cast<uint8_t>(_volumeCounter[chNum])) | (128 + 64);
            }
            _vCDop[chNum] = 0;
        } else if (b == 0xFC) {
            _envT = 12;
        } else if (b == 0xFE) {
            _envT = 14;
        }

        _chPtr[chNum]++;
    } while (true);

    _skipCounter[chNum] = _skip[chNum];
}

} // namespace vt
