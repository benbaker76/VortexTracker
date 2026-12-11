// libvt: Pro Sound Creator (.psc) to VTM converter (port of
// LibVT/Modules/PSC2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/PSC2VTM.h"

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
        throw std::out_of_range("PSC2VTM: read outside the module");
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

// Helpers.CopyCharsToString(byte[], index, length): one char per byte
// (Latin-1), as many as there are.
std::string CopyChars(const uint8_t* source, size_t sourceLength, size_t sourceIndex, size_t length)
{
    std::string result;

    for (size_t i = sourceIndex; i < sourceLength && i < sourceIndex + length; i++)
        result.push_back(static_cast<char>(source[i]));

    return result;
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

PSC PSC::FromBytes(const std::vector<uint8_t>& data)
{
    PSC psc;

    for (size_t i = 0; i < psc.MusicName.size(); i++)
        psc.MusicName[i] = StructByte(data, i);

    psc.UnknownPointer = StructWord(data, 69);
    psc.PatternsPointer = StructWord(data, 71);
    psc.Delay = StructByte(data, 73);
    psc.OrnamentsPointer = StructWord(data, 74);

    for (size_t i = 0; i < psc.SamplesPointers.size(); i++)
        psc.SamplesPointers[i] = StructWord(data, 76 + i * 2);

    return psc;
}

bool PSC2VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _psc = PSC::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    int i, j, k, l, jl, nb, n, tmp, zo;

    _psc1_00 = _psc.MusicName[8] >= '0' && _psc.MusicName[8] <= '3';
    // Move(PSC.PSC_MusicName[$19], _vtm.Title[1], 20);
    // Move(PSC.PSC_MusicName[$31], _vtm.Author[1], 20);
    _vtm->Title = Latin1ToUtf8(TrimEnd(CopyChars(_psc.MusicName.data(), _psc.MusicName.size(), 0x19, 20)));
    _vtm->Author = Latin1ToUtf8(TrimEnd(CopyChars(_psc.MusicName.data(), _psc.MusicName.size(), 0x31, 20)));

    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->InitialDelay = _psc.Delay;
    _cDelay = _psc.Delay;
    _vtm->Positions.Loop = 0;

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
        _volumeCounter[k] = 0;
        _prevVol[k] = 15;
        _initVol[k] = 15;
        _curSam[k] = 0;
        _envEn[k] = false;
        _ornUsed[k] = 0;
    }

    _envT = 0;
    _envP = 0;
    _nOrns = 0;
    _nSams = 0;
    _pos = 0;
    _patMax = 0;
    _pp = static_cast<uint16_t>(_psc.PatternsPointer + 1);

    while (_pos < 256) {
        int nl = At(data, _pp);
        _pp++;

        if (nl == 255) {
            // j := WordPtr(@PSC.Index[pp])^;
            j = ToUInt16(data, _pp);
            i = (j - _psc.PatternsPointer) / 8;

            if (i <= _pos)
                _vtm->Positions.Loop = i;

            break;
        }

        if (nl > MaxPatternLength)
            nl = MaxPatternLength;

        // Move(PSC.Index[pp], ChPtr, 6);  (Buffer.BlockCopy: all 6 bytes or throw)
        At(data, _pp + 5);

        for (k = 0; k < 3; k++)
            _chPtr[k] = ToUInt16(data, _pp + k * 2);

        _pp = static_cast<uint16_t>(_pp + 7);
        j = _patMax;

        // C# compared with _pats.Length, the element count of the
        // [MaxPatternCount, 3] array.
        if (_patMax > MaxPatternCount * 3)
            return result;

        for (i = 0; i < _patMax; i++) {
            if (_pats[i][0] == _chPtr[0] && _pats[i][1] == _chPtr[1] && _pats[i][2] == _chPtr[2]) {
                j = i;
                break;
            }
        }

        if (j == _patMax) {
            _patMax++;
            // throws for the 86th distinct pattern, as C#'s _pats[j, 0] did
            _pats.at(j)[0] = _chPtr[0];
            _pats.at(j)[1] = _chPtr[1];
            _pats.at(j)[2] = _chPtr[2];
        }

        _vtm->Positions.Value[_pos] = j;
        _pos++;

        if (_vtm->Patterns[j] == nullptr) {
            _vtm->Patterns[j] = std::make_unique<Pattern>();
            Pattern& pattern = *_vtm->Patterns[j];
            _nsC = 0;
            _nsB = 0;

            for (k = 0; k < 3; k++) {
                _prevVol1[k] = _prevVol[k];
                _prevVol[k] = 0;
                _skipCounter[k] = 1;
                _ornEnabled[k] = false;
                _ornSet[k] = -1;
            }

            pattern.Length = nl;
            i = 0;

            while (i < nl) {
                if (_cDelay == 0)
                    _cDelay = 256;

                for (k = 0; k < 3; k++) {
                    if (_volumeCounter[k] != 0) {
                        if (_volumeCounter[k] > 0) {
                            n = (_cDelay + _vCDop[k]) / _volumeCounter[k];
                            _vCDop[k] = (_cDelay + _vCDop[k]) % _volumeCounter[k];

                            if (_prevVol[k] == 0)
                                n += _prevVol1[k];
                            else
                                n += _prevVol[k];

                            if (n > 15)
                                n = 15;

                            if (n != _prevVol[k]) {
                                pattern.Lines[i].Channel[k].Volume = static_cast<int8_t>(n);
                                _prevVol[k] = static_cast<int8_t>(n);
                            }
                        } else {
                            n = (_cDelay + _vCDop[k]) / -_volumeCounter[k];
                            _vCDop[k] = (_cDelay + _vCDop[k]) % -_volumeCounter[k];

                            if (_prevVol[k] == 0)
                                n = _prevVol1[k] - n;
                            else
                                n = _prevVol[k] - n;

                            if (n < 0)
                                n = 0;

                            if (n != _prevVol[k]) {
                                pattern.Lines[i].Channel[k].Volume = static_cast<int8_t>(n);

                                if (n != 0)
                                    _prevVol[k] = static_cast<int8_t>(n);
                            }
                        }
                    }
                }

                for (k = 0; k < 3; k++) {
                    _ntSet[k] = false;
                    _skipCounter[k]--;

                    if (_skipCounter[k] == 0)
                        PatternInterpreter(data, j, i, k);
                }

                for (k = 0; k < 3; k++) {
                    if (_envEn[k]) {
                        if ((pattern.Lines[i].Channel[k].Envelope == 15) || !_envSet[k]) {
                            pattern.Lines[i].Channel[k].Envelope = static_cast<uint8_t>(_envT);
                            pattern.Lines[i].Envelope = static_cast<uint16_t>(_envP);
                            pattern.Lines[i].Channel[k].Ornament = static_cast<uint8_t>(_ornUsed[k]);
                            _envSet[k] = true;
                        }
                    }
                }

                for (k = 2; k >= 0; k--) {
                    if (_ntSet[k] && IsNsInSam(data, _curSam[k])) {
                        _nsC = 0;
                        break;
                    }
                }

                _nsC = (_nsC + _nsB) & 0x1F;
                pattern.Lines[i].Noise = static_cast<uint8_t>(_nsC);
                i++;
            }
        }
    }

    _vtm->Positions.Length = _pos;
    zo = 0;

    for (i = 0; i < 32; i++) {
        l = _orns[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Ornaments.size()))) {
            // j := WordPtr(@PSC.Index[PSC.PSC_OrnamentsPointer + i * 2])^;
            j = ToUInt16(data, _psc.OrnamentsPointer + i * 2);

            if (!_psc1_00)
                j += _psc.OrnamentsPointer;

            jl = j;
            k = nb = n = 0;

            do {
                j = jl;

                do {
                    tmp = n;
                    n += static_cast<int8_t>(At(data, j + 1));

                    if ((n < -0x55) || (n > 0x55))
                        break;

                    if (static_cast<int8_t>(At(data, j)) >= 0) {
                        nb = tmp;
                        jl = j;
                    }

                    k++;
                    j += 2;

                    if (k == MaxOrnamentLength)
                        break;
                } while (((At(data, j - 2) & (64 + 32)) != 0) && ((At(data, j - 2) & (64 + 32)) != 32) &&
                         ((At(data, j - 2) & (64 + 32)) != 64));

                if ((At(data, j - 2) & (64 + 32)) == 64)
                    break;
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
                    Pattern& pattern = *_vtm->Patterns[i];

                    for (j = 0; j < pattern.Length; j++) {
                        for (k = 0; k < 3; k++) {
                            if (pattern.Lines[j].Channel[k].Ornament == 16)
                                pattern.Lines[j].Channel[k].Ornament = 0;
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
                Pattern& pattern = *_vtm->Patterns[i];

                for (j = 0; j < pattern.Length; j++) {
                    for (k = 0; k < 3; k++) {
                        if (pattern.Lines[j].Channel[k].Ornament > zo)
                            pattern.Lines[j].Channel[k].Ornament--;
                        else if (pattern.Lines[j].Channel[k].Ornament == zo)
                            pattern.Lines[j].Channel[k].Ornament = 0;
                    }
                }
            }
        }
    }

    for (i = 0; i < 32; i++) {
        l = _orns[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Ornaments.size()))) {
            _vtm->Ornaments.at(l) = std::make_unique<Ornament>();
            Ornament& ornament = *_vtm->Ornaments[l];
            ornament.Loop = 0;
            // j := WordPtr(@PSC.Index[PSC.PSC_OrnamentsPointer + i * 2])^;
            j = ToUInt16(data, _psc.OrnamentsPointer + i * 2);

            if (!_psc1_00)
                j += _psc.OrnamentsPointer;

            jl = j;
            k = nb = n = 0;

            do {
                j = jl;

                do {
                    tmp = n;
                    n += static_cast<int8_t>(At(data, j + 1));

                    if ((n < -0x55) || (n > 0x55))
                        break;

                    if (static_cast<int8_t>(At(data, j)) >= 0) {
                        ornament.Loop = k;
                        nb = tmp;
                        jl = j;
                    }

                    k++;
                    ornament.Offsets[k - 1] = static_cast<int8_t>(n);
                    j += 2;

                    if (k == MaxOrnamentLength)
                        break;
                } while (((At(data, j - 2) & (64 + 32)) != 0) && ((At(data, j - 2) & (64 + 32)) != 32) &&
                         ((At(data, j - 2) & (64 + 32)) != 64));

                if ((At(data, j - 2) & (64 + 32)) == 64) {
                    ornament.Loop = k - 1;
                    break;
                }
            } while ((k != MaxOrnamentLength) && (n != nb) && (n >= -0x55) && (n <= 0x55));

            ornament.Length = k;
        }
    }

    for (i = 0; i < 32; i++) {
        l = _sams[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Samples.size()))) {
            _vtm->Samples.at(l) = std::make_unique<Sample>();
            Sample& sample = *_vtm->Samples[l];
            sample.Loop = 0;
            j = _psc.SamplesPointers[i];

            if (!_psc1_00)
                j += 0x4C;

            k = 0;

            do {
                if (static_cast<int8_t>(At(data, j + 4)) >= 0)
                    sample.Loop = static_cast<uint8_t>(k);

                SampleTick& tick = sample.Ticks[k];
                tick = SampleTick{};
                tick.Ton_Accumulation = true;
                // _vtm.Samples[l].Items[k].Add_to_Ton := WordPtr(@PSC.Index[j])^;
                tick.AddToTone = static_cast<int16_t>(ToUInt16(data, j));
                tick.Mixer_Ton = (At(data, j + 4) & 1) == 0;
                tick.Mixer_Noise = (At(data, j + 4) & 8) == 0;
                tick.Envelope_Enabled = (At(data, j + 4) & 16) == 0;

                if ((At(data, j + 4) & (2 + 4)) == 2) {
                    tick.Amplitude_Sliding = true;
                    tick.Amplitude_Slide_Up = true;
                } else if ((At(data, j + 4) & (2 + 4)) == 4) {
                    tick.Amplitude_Sliding = true;
                    tick.Amplitude_Slide_Up = false;
                }

                tick.Amplitude = static_cast<uint8_t>(At(data, j + 3) & 15);
                tick.Envelope_or_Noise_Accumulation = true;

                if (tick.Envelope_Enabled || tick.Mixer_Noise)
                    tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(At(data, j + 2));

                k++;
                j += 6;

                if (k == MaxSampleLength)
                    break;
            } while (((At(data, j - 2) & (64 + 32)) != 0) && ((At(data, j - 2) & (64 + 32)) != 32) &&
                     ((At(data, j - 2) & (64 + 32)) != 64));

            if (((At(data, j - 2) & (64 + 32)) == 64) && (k < MaxSampleLength)) {
                sample.Loop = static_cast<uint8_t>(k);
                k++;
                sample.Ticks[k - 1] = SampleTick{};
            }

            sample.Length = static_cast<uint8_t>(k);
        }
    }

    return result;
}

void PSC2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    bool quit = false;
    bool vcSet = false;
    bool ornOff = false;
    bool ornOn = false;
    int a;
    int i;
    int quitCounter = 0;
    Line& line = _vtm->Patterns[patNum]->Lines[lnNum];
    ChannelLine& channel = line.Channel[chNum];

    do {
        quitCounter++;

        if (quitCounter > 65536 * 2)
            return;

        uint8_t b = At(data, _chPtr[chNum]);

        if (b >= 0xC0) {
            _skipCounter[chNum] = static_cast<uint8_t>(b - 0xBF);
            i = -1;

            if (ornOn) {
                if (!_ornEnabled[chNum] || (_ornSet[chNum] != _ornUsed[chNum])) {
                    if (_ornSet[chNum] >= 0)
                        i = _ornSet[chNum];
                }

                _ornEnabled[chNum] = true;
            }

            if (ornOff && _ornEnabled[chNum]) {
                i = 0;
                _ornEnabled[chNum] = false;
            }

            if (i >= 0) {
                _ornUsed[chNum] = static_cast<int8_t>(i);
                channel.Ornament = static_cast<uint8_t>(i);

                if (channel.Envelope == 0) {
                    _envSet[chNum] = false;
                    channel.Envelope = 15;
                }
            }

            quit = true;
        } else if (b >= 0xA0 && b <= 0xBF) {
            a = b - 0xA0;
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

            _ornSet[chNum] = static_cast<int8_t>(i);
        } else if (b >= 0x7E && b <= 0x9F) {
            if (b >= 0x80) {
                a = b - 0x80;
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

                _curSam[chNum] = a;
                channel.Sample = static_cast<uint8_t>(i);
            }
        } else if (b == 0x6B) {
            _chPtr[chNum]++;
            channel.AdditionalCommand.Number = 1;
            channel.AdditionalCommand.Delay = 1;
            channel.AdditionalCommand.Parameter = At(data, _chPtr[chNum]);
        } else if (b == 0x6C) {
            _chPtr[chNum]++;
            channel.AdditionalCommand.Number = 2;
            channel.AdditionalCommand.Delay = 1;
            channel.AdditionalCommand.Parameter = At(data, _chPtr[chNum]);
        } else if (b == 0x6D) {
            _chPtr[chNum]++;
            channel.AdditionalCommand.Number = 3;
            channel.AdditionalCommand.Delay = 1;
            channel.AdditionalCommand.Parameter = At(data, _chPtr[chNum]);
        } else if (b == 0x6E) {
            _chPtr[chNum]++;
            channel.AdditionalCommand.Number = 11;
            channel.AdditionalCommand.Parameter = At(data, _chPtr[chNum]);
            _cDelay = At(data, _chPtr[chNum]);
        } else if (b == 0x6F) {
            ornOff = true;
            _chPtr[chNum]++;
        } else if (b == 0x70) {
            vcSet = true;
            _chPtr[chNum]++;
            _volumeCounter[chNum] = At(data, _chPtr[chNum]);

            if ((_volumeCounter[chNum] & 0x40) != 0)
                _volumeCounter[chNum] = static_cast<int8_t>(_volumeCounter[chNum]) | 128;

            _vCDop[chNum] = 0;
        } else if (b == 0x71) {
            // Break_Ornament_Loop := True; //not available in PT3
            _chPtr[chNum]++;
        } else if (b == 0x7A) {
            _chPtr[chNum]++;

            if (chNum == 1) {
                _envSet[0] = false;
                _envSet[1] = false;
                _envSet[2] = false;
                i = At(data, _chPtr[1]) & 15;

                if (i == 0)
                    i = 9;
                else if (i == 15)
                    i = 7;

                _envT = i;
                // EnvP := WordPtr(@PSC.Index[ChPtr[1] + 1])^;
                _envP = ToUInt16(data, _chPtr[1] + 1);
                _chPtr[1] = static_cast<uint16_t>(_chPtr[1] + 2);
            }
        } else if (b == 0x7B) {
            _chPtr[chNum]++;

            if (chNum == 1)
                _nsB = At(data, _chPtr[1]) & 0x1F;
        } else if (b == 0x7C) {
            channel.Note = -2;
        } else if (b == 0x7D) {
            // OrnOff := True;
            // Break_Sample_Loop := True //not available in PT3
            channel.Note = -2;
        } else if (b >= 0x58 && b <= 0x66) {
            i = b - 0x57;
            _initVol[chNum] = static_cast<int8_t>(i);

            if (_prevVol[chNum] != i) {
                _prevVol[chNum] = static_cast<int8_t>(i);
                channel.Volume = static_cast<int8_t>(i);
            }

            if (_envEn[chNum]) {
                _envSet[chNum] = false;
                _envEn[chNum] = false;

                channel.Envelope = 15;
                i = 0;

                if (_ornEnabled[chNum])
                    i = _ornUsed[chNum];

                channel.Ornament = static_cast<uint8_t>(i);
                _ornUsed[chNum] = static_cast<int8_t>(i);
            }
        } else if (b == 0x57) {
            if (_prevVol[chNum] != 15) {
                _initVol[chNum] = 15;
                _prevVol[chNum] = 15;

                channel.Volume = 15;
            }

            _envSet[chNum] = false;
            _envEn[chNum] = true;
        } else if (b <= 0x56) {
            ornOn = true;
            channel.Note = static_cast<int8_t>(b);

            if (_initVol[chNum] != _prevVol[chNum]) {
                _prevVol[chNum] = _initVol[chNum];
                channel.Volume = _initVol[chNum];
            }

            if (!vcSet)
                _volumeCounter[chNum] = 0;

            _ntSet[chNum] = true;
        } else {
            _chPtr[chNum]++;
        }

        _chPtr[chNum]++;
    } while (!quit);
}

bool PSC2VTM::IsNsInSam(const std::vector<uint8_t>& data, int sn)
{
    bool result = false;
    int j, k;

    j = _psc.SamplesPointers.at(sn);

    if (!_psc1_00)
        j += 0x4C;

    k = 0;

    do {
        if ((At(data, j + 4) & 8) == 0) {
            result = true;
            return result;
        }

        k++;
        j += 6;

        if (k == MaxSampleLength)
            break;
    } while (((At(data, j - 2) & (64 + 32)) != 0) && ((At(data, j - 2) & (64 + 32)) != 32) &&
             ((At(data, j - 2) & (64 + 32)) != 64));

    return result;
}

} // namespace vt
