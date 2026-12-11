// libvt: Pro Sound Maker (.psm) to VTM converter (port of
// LibVT/Modules/PSM2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/PSM2VTM.h"

#include "vt/VTM.h"
#include "vt/VTModule.h"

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
        throw std::out_of_range("PSM2VTM: read outside the module");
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

// Char.IsWhiteSpace for the chars Encoding.ASCII produces.
bool IsWhiteSpace(char c)
{
    return (c >= 0x09 && c <= 0x0D) || c == 0x20;
}

// string.Trim()
std::string Trim(const std::string& s)
{
    size_t begin = 0;
    size_t end = s.size();

    while (begin < end && IsWhiteSpace(s[begin]))
        begin++;

    while (end > begin && IsWhiteSpace(s[end - 1]))
        end--;

    return s.substr(begin, end - begin);
}

} // namespace

PSM PSM::FromBytes(const std::vector<uint8_t>& data)
{
    PSM psm;
    psm.PositionsPointer = StructWord(data, 0);
    psm.SamplesPointer = StructWord(data, 2);
    psm.OrnamentsPointer = StructWord(data, 4);
    psm.PatternsPointer = StructWord(data, 6);
    return psm;
}

bool PSM2VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _psm = PSM::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    int i, j, k, l, len;
    uint16_t w = 0, wo;
    uint8_t b0, b1, b2;
    uint8_t ls, lc, lp;

    i = _psm.PositionsPointer;
    std::string s;

    if ((i > 8) && (i <= 65536 - 8)) {
        i -= 8;
        // move(PSM.PSM_Remark, s[1], i);  (Encoding.ASCII: bytes over 127 become '?')
        for (int n = 0; n < i; n++) {
            uint8_t c = StructByte(data, 8 + static_cast<size_t>(n));
            s.push_back(c < 0x80 ? static_cast<char>(c) : '?');
        }

        static const std::string psm1("psm1\0", 5);

        if (s == psm1)
            s.clear();
        else if ((i > 5) && (s.compare(0, 5, psm1) == 0))
            s = s.substr(5, i - 5);
    }

    s = Trim(s);

    if (s.length() > 32) {
        _vtm->Author = s.substr(32);  // Extract characters from index 32 onwards
        s = s.substr(0, 32);          // Trim `s` to 32 characters

        if (_vtm->Author.length() > 32)
            _vtm->Author = _vtm->Author.substr(0, 32);
    } else {
        _vtm->Author = "";
    }

    _vtm->Title = s;
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->Positions.Loop = 0;

    for (i = 0; i < 256; i++)
        _vtm->Positions.Value[i] = 0;

    for (i = 0; i < 16; i++)
        _vtm->Ornaments[i] = nullptr;

    for (i = 1; i < 32; i++)
        _vtm->Samples[i] = nullptr;

    _maxSample = 0;

    for (i = 0; i < 3; i++)
        _sam[i] = -1;

    for (i = 0; i < 15; i++) {
        for (j = 0; j < 16; j++)
            _samples[i][j] = 0;
    }

    _maxOrnament = 0;

    for (i = 0; i < 32; i++)
        _ornaments[i] = 0;

    for (i = 0; i <= MaxPatternIndex; i++)
        _vtm->Patterns[i] = nullptr;

    for (k = 0; k < 3; k++) {
        _nt[k] = -128;
        _vol[k] = 15;
    }

    _patMax = 0;
    _pos = 0;

    while (_pos < 256) {
        _cPat.Numb = At(data, _psm.PositionsPointer + _pos * 2);
        _cPat.Trans = static_cast<int8_t>(At(data, _psm.PositionsPointer + _pos * 2 + 1));

        if (_cPat.Numb == 255) {
            if (_cPat.Trans != -1)
                _vtm->Positions.Loop = static_cast<uint8_t>(_cPat.Trans);

            break;
        }

        j = _patMax;

        if (_patMax > MaxPatternIndex)
            return result;

        for (i = 0; i < _patMax; i++) {
            if ((_pats[i].Numb == _cPat.Numb) && (_pats[i].Trans == _cPat.Trans)) {
                j = i;
                break;
            }
        }

        if (j == _patMax) {
            _patMax++;
            _pats[j] = _cPat;
        }

        _vtm->Positions.Value[_pos] = j;
        _pos++;

        if (_vtm->Patterns[j] == nullptr) {
            _vtm->Patterns[j] = std::make_unique<Pattern>();
            Pattern& pattern = *_vtm->Patterns[j];

            for (k = 0; k < 3; k++) {
                _wasEn[k] = false;
                _prevSam[k] = 0;
                _retCnt[k] = 0;
                _nt[k] = static_cast<int8_t>(static_cast<uint8_t>(_nt[k]) | 128);
                _skipCounter[k] = 1;
            }

            // Move(PSM.Index[PSM.PSM_PatternsPointer + CPat.Numb * 7], Ch, 7);
            // (Array.Copy: all 7 bytes or throw)
            int chAddr = _psm.PatternsPointer + _cPat.Numb * 7;
            At(data, chAddr + 6);
            _ch.Dl = At(data, chAddr);

            for (k = 0; k < 3; k++)
                _ch.Ptr[k] = ToUInt16(data, chAddr + 1 + k * 2);

            if (_pos == 1)
                _vtm->InitialDelay = _ch.Dl;

            i = 0;
            bool quit = false;

            while ((i < MaxPatternLength) && !quit) {
                for (k = 2; k >= 0; k--) {
                    _skipCounter[k]--;

                    if (_skipCounter[k] == 0) {
                        if ((k == 2) && (At(data, _ch.Ptr[2]) == 255)) {
                            i--;
                            quit = true;
                            break;
                        }

                        PatternInterpreter(data, j, i, k);
                    }
                }

                i++;
            }

            pattern.Lines[0].Channel[0].AdditionalCommand.Number = 11;
            pattern.Lines[0].Channel[0].AdditionalCommand.Parameter = _ch.Dl;
            pattern.Length = i;
        }
    }

    _vtm->Positions.Length = _pos;

    if (_vtm->Positions.Loop >= _pos)
        _vtm->Positions.Loop = _pos - 1;

    for (i = 0; i < 32; i++) {
        j = _ornaments[i];

        if (j != 0) {
            _vtm->Ornaments[j] = std::make_unique<Ornament>();
            Ornament& ornament = *_vtm->Ornaments[j];
            // wo := WordPtr(@PSM.Index[PSM.PSM_OrnamentsPointer + i * 2])^;
            wo = ToUInt16(data, _psm.OrnamentsPointer + i * 2);
            k = At(data, wo) & 31;

            ornament.Length = k + 1;

            if (static_cast<int8_t>(At(data, wo + 1)) >= 0) {
                ornament.Length = k + 2;
                ornament.Loop = k + 1;
                ornament.Offsets[k + 1] = 0;
            } else {
                ornament.Loop = At(data, wo + 1) & 31;
            }

            if (ornament.Loop >= ornament.Length)
                ornament.Loop = ornament.Length - 1;

            for (l = 0; l <= k; l++)
                ornament.Offsets[l] = static_cast<int8_t>(At(data, wo + 2 + l));
        }
    }

    for (i = 0; i < 15; i++) {
        for (j = 0; j < 16; j++) {
            k = _samples[i][j];

            if ((k != 0) && (_vtm->Samples[k] == nullptr)) {
                _vtm->Samples[k] = std::make_unique<Sample>();
                Sample& sample = *_vtm->Samples[k];

                // C# SampleTick is a class, and "Ticks[a] = Ticks[b]" below
                // makes both slots the same object, so a change made through
                // one slot shows in the other. Ticks are values here, so the
                // slots refer to objects in `pool` until the sample is done.
                std::vector<SampleTick> pool(sample.Ticks.begin(), sample.Ticks.end());
                std::array<size_t, MaxSampleLength> slot{};

                for (size_t n = 0; n < slot.size(); n++)
                    slot[n] = n;

                auto tick = [&](int n) -> SampleTick& { return pool[slot.at(static_cast<size_t>(n))]; };
                auto newTick = [&](int n) {
                    slot.at(static_cast<size_t>(n)) = pool.size();
                    pool.push_back(SampleTick{});
                };

                // wo := WordPtr(@PSM.Index[PSM.PSM_SamplesPointer + i * 2])^;
                wo = ToUInt16(data, _psm.SamplesPointer + i * 2);

                len = At(data, wo) & 31;

                for (l = 0; l <= len; l++) {
                    newTick(l);
                    b0 = At(data, wo + 2 + l * 3);
                    b1 = At(data, wo + 2 + l * 3 + 1);
                    b2 = At(data, wo + 2 + l * 3 + 2);
                    w = static_cast<uint16_t>(((b1 & 7) << 8) + b2);

                    if ((b1 & 4) != 0)
                        w = static_cast<uint16_t>(w | 0xF800);

                    SampleTick& t = tick(l);
                    t.AddToTone = static_cast<int16_t>(w);
                    t.Ton_Accumulation = true;
                    t.Amplitude = static_cast<uint8_t>(b0 & 15);

                    if (j > 0)
                        t.Amplitude = static_cast<uint8_t>(t.Amplitude | 16);

                    t.Mixer_Noise = static_cast<int8_t>(b0) >= 0;
                    t.Mixer_Ton = (b0 & 0x10) == 0;

                    if (t.Mixer_Noise)
                        t.Add_to_Envelope_or_Noise = static_cast<int8_t>(b1 >> 3);
                }

                b0 = At(data, wo);
                b1 = At(data, wo + 1);

                if ((b1 & 0xE0) == 0) {
                    len++;
                    newTick(len);
                    sample.Loop = static_cast<uint8_t>(len);
                } else {
                    if ((b0 & 0x20) == 0)
                        b0 = static_cast<uint8_t>(b0 >> 6);
                    else
                        b0 = static_cast<uint8_t>(-((b0 >> 6) + 1));

                    b2 = static_cast<uint8_t>(b1 & 31);
                    sample.Loop = b2;
                    ls = static_cast<uint8_t>(len - b2);

                    if (b0 != 0) {
                        do {
                            b2 = sample.Loop;
                            lc = static_cast<uint8_t>(b1 >> 5);
                            lp = static_cast<uint8_t>(len + 1);

                            while ((len < MaxSampleLength - 1) && (lc > 0)) {
                                l = 0;

                                while ((l <= ls) && (len + l < MaxSampleLength - 1)) {
                                    size_t source = slot.at(static_cast<size_t>(b2 + l));
                                    slot.at(static_cast<size_t>(len + l + 1)) = source;
                                    SampleTick& t = tick(len + l + 1);

                                    if (j > 0) {
                                        t.Amplitude = static_cast<uint8_t>(t.Amplitude + b0);
                                    } else if (static_cast<int8_t>(b0) < -1) {
                                        t.Amplitude = static_cast<uint8_t>(t.Amplitude + b0);

                                        if (static_cast<int8_t>(t.Amplitude) < 0)
                                            t.Amplitude = 0;
                                    } else if (static_cast<int8_t>(b0) > 1) {
                                        t.Amplitude = static_cast<uint8_t>(t.Amplitude + b0);

                                        if (t.Amplitude > 15)
                                            t.Amplitude = 15;
                                    }

                                    l++;
                                }

                                len += l;
                                lc--;
                            }

                            if (lp != len + 1)
                                sample.Loop = lp;

                            if ((j == 0) && (static_cast<int8_t>(b0) == -1)) {
                                tick(lp).Amplitude_Sliding = true;
                                tick(lp).Amplitude_Slide_Up = false;
                                break;
                            } else if ((j == 0) && (b0 == 1)) {
                                tick(lp).Amplitude_Sliding = true;
                                tick(lp).Amplitude_Slide_Up = true;
                                break;
                            }
                        } while (len < MaxSampleLength - 1);
                    }
                }

                sample.Length = static_cast<uint8_t>(len + 1);

                if (sample.Loop >= sample.Length)
                    sample.Loop = static_cast<uint8_t>(sample.Length - 1);

                if (j > 0) {
                    for (l = 0; l <= len; l++) {
                        SampleTick& t = tick(l);
                        t.Amplitude = static_cast<uint8_t>(t.Amplitude + static_cast<uint8_t>(j - 15));

                        if (static_cast<int8_t>(t.Amplitude) < 0) {
                            t.Amplitude = 0;
                        } else if (t.Amplitude >= 16) {
                            t.Amplitude = 15;
                            t.Envelope_Enabled = true;
                        }
                    }
                }

                for (size_t n = 0; n < slot.size(); n++)
                    sample.Ticks[n] = pool[slot[n]];
            }
        }
    }

    return result;
}

void PSM2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    bool quit = false;
    uint16_t patAddr;
    uint8_t b;
    int i;
    Line& line = _vtm->Patterns[patNum]->Lines[lnNum];
    ChannelLine& channel = line.Channel[chNum];

    patAddr = _ch.Ptr[chNum];

    if (_retCnt[chNum] != 0) {
        _retCnt[chNum]--;

        if (_retCnt[chNum] == 0)
            patAddr = _retAddress[chNum];
    }

    do {
        uint8_t c = At(data, patAddr);

        if (c <= 0x5F) {
            if (_nt[chNum] < 0)
                _nt[chNum] = static_cast<int8_t>(_pats[patNum].Trans + 48 - c);
            else
                _nt[chNum] = static_cast<int8_t>(_nt[chNum] - static_cast<int8_t>(c));

            if (_nt[chNum] < 0)
                _nt[chNum] = static_cast<int8_t>(_nt[chNum] + 96);

            b = static_cast<uint8_t>(_nt[chNum] + 2);

            if (static_cast<int8_t>(b) < 0)
                b = 0;
            else if (b > 95)
                b = 95;

            channel.Note = static_cast<int8_t>(b);

            if (_ornTick[chNum] < 0)
                _ornTick[chNum] = static_cast<int8_t>(_ornTick[chNum] & 0xE0);
            else
                _ornTick[chNum] = static_cast<int8_t>(_ornTick[chNum] & 0xC0);

            if (((_ornTick[chNum] & 0x40) != 0) && (_orn[chNum] >= 33)) {
                _wasEn[chNum] = true;
                channel.Volume = 15;

                if (_envType[chNum] >= 0xB1) {
                    channel.Envelope = static_cast<uint8_t>(_envType[chNum] - 0xB1 + 8);

                    if (_envDiv[chNum] >= 0xF1)
                        line.Envelope = static_cast<uint16_t>((_envDiv[chNum] & 15) << 8);
                    else
                        line.Envelope = _envDiv[chNum];

                    _ornTick[chNum] = static_cast<int8_t>(_ornTick[chNum] | 0x40);
                } else {
                    b = static_cast<uint8_t>(_envType[chNum] - 0xA1);
                    channel.Envelope = static_cast<uint8_t>(((b & 3) << 1) | 8);
                    b = static_cast<uint8_t>((b & 12) * 3 + _nt[chNum]);

                    if (b >= 48) {
                        b -= 48;

                        if (b >= 48)
                            b -= 48;
                    }

                    if (b > 45)
                        b = 45;

                    line.Envelope = VTModule::PT3NoteTable_ST[b + 48 + 2];
                }
            }

            quit = true;
        } else if (c == 0x60) {
            channel.Note = -2;
            quit = true;
        } else if (c >= 0x61 && c <= 0x6F) {
            _sam[chNum] = static_cast<int8_t>(c - 0x61);
        } else if (c >= 0x70 && c <= 0x8F) {
            _orn[chNum] = static_cast<int8_t>(c - 0x70);
            _ornTick[chNum] = 0;

            channel.Envelope = 15;

            b = static_cast<uint8_t>(_ornaments[_orn[chNum]]);

            if (b == 0) {
                if (_maxOrnament < 15) {
                    _maxOrnament++;
                    _ornaments[_orn[chNum]] = _maxOrnament;
                    b = static_cast<uint8_t>(_maxOrnament);
                }
            }

            channel.Ornament = b;
        } else if (c == 0x90) {
            quit = true;
        } else if (c >= 0x91 && c <= 0x9F) {
            _vol[chNum] = static_cast<uint8_t>(c - 0x90);
            channel.Volume = static_cast<int8_t>(_vol[chNum]);
        } else if (c == 0xA0) {
            _ornTick[chNum] = static_cast<int8_t>(c);
            channel.Envelope = 15;
            channel.Ornament = 0;
        } else if (c >= 0xA1 && c <= 0xB0) {
            _orn[chNum] = 33;
            _ornTick[chNum] = static_cast<int8_t>(_ornTick[chNum] | 0x40);
            _envType[chNum] = c;
        } else if (c >= 0xB1 && c <= 0xB7) {
            _wasEn[chNum] = true;
            channel.Volume = 15;
            _envType[chNum] = c;
            patAddr++;
            _envDiv[chNum] = At(data, patAddr);
            channel.Envelope = static_cast<uint8_t>(_envType[chNum] - 0xB1 + 8);

            if (_envDiv[chNum] >= 0xF1)
                line.Envelope = static_cast<uint16_t>((_envDiv[chNum] & 15) << 8);
            else
                line.Envelope = _envDiv[chNum];

            _ornTick[chNum] = static_cast<int8_t>(_ornTick[chNum] | 0x40);
        } else if (c >= 0xB8 && c <= 0xF8) {
            _skp[chNum] = static_cast<int8_t>(c - 0xB7);
        } else if (c == 0xF9) {
            _retAddress[chNum] = static_cast<uint16_t>(patAddr + 4);
            _retCnt[chNum] = At(data, patAddr + 3);
            // PatAddr := WordPtr(@PSM.Index[PatAddr])^ - 1;
            patAddr = static_cast<uint16_t>(ToUInt16(data, patAddr + 1) - 1);
        } else if (c >= 0xFA && c <= 0xFB) {
            _orn[chNum] = static_cast<int8_t>(c - 0xFA + 32);
        } else {
            quit = true;
        }

        patAddr++;
    } while (!quit);

    if (_sam[chNum] >= 0) {
        b = static_cast<uint8_t>(((_ornTick[chNum] & 0x40) != 0 ? 1 : 0) * _vol[chNum]);
        auto& samples = _samples.at(static_cast<size_t>(_sam[chNum]));

        if (samples.at(b) == 0) {
            if (_maxSample < 31) {
                _maxSample++;
                samples[b] = _maxSample;
            } else {
                for (i = 15; i >= 0; i--) {
                    if (samples[i] != 0) {
                        samples[b] = samples[i];
                        break;
                    }
                }
            }
        }

        b = static_cast<uint8_t>(samples[b]);

        if ((channel.Note != -1) && (_prevSam[chNum] != b)) {
            _prevSam[chNum] = b;
            channel.Sample = b;
        }
    }

    if (_wasEn[chNum] && ((_ornTick[chNum] & 0x40) == 0)) {
        _wasEn[chNum] = false;
        channel.Volume = static_cast<int8_t>(_vol[chNum]);
    }

    _ch.Ptr[chNum] = patAddr;
    _skipCounter[chNum] = _skp[chNum];
}

} // namespace vt
