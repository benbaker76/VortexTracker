// libvt: Fast Tracker (.ftc) to VTM converter (port of
// LibVT/Modules/FTC2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/FTC2VTM.h"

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
        throw std::out_of_range("FTC2VTM: read outside the module");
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

// string.Trim() on a Latin-1 string.
std::string Trim(const std::string& s)
{
    size_t begin = 0;
    size_t end = s.size();

    while (begin < end && IsWhiteSpace(static_cast<uint8_t>(s[begin])))
        begin++;

    while (end > begin && IsWhiteSpace(static_cast<uint8_t>(s[end - 1])))
        end--;

    return s.substr(begin, end - begin);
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

FTC FTC::FromBytes(const std::vector<uint8_t>& data)
{
    FTC ftc;

    for (size_t i = 0; i < ftc.MusicName.size(); i++)
        ftc.MusicName[i] = StructByte(data, i);

    ftc.Delay = StructByte(data, 69);
    ftc.Loop_Position = StructByte(data, 70);
    ftc.Slack = static_cast<int32_t>(StructWord(data, 71) | (static_cast<uint32_t>(StructWord(data, 73)) << 16));
    ftc.PatternsPointer = StructWord(data, 75);

    for (size_t i = 0; i < ftc.Slack2.size(); i++)
        ftc.Slack2[i] = StructByte(data, 77 + i);

    for (size_t i = 0; i < ftc.SamplesPointers.size(); i++)
        ftc.SamplesPointers[i] = StructWord(data, 82 + i * 2);

    for (size_t i = 0; i < ftc.OrnamentsPointers.size(); i++)
        ftc.OrnamentsPointers[i] = StructWord(data, 146 + i * 2);

    return ftc;
}

FTC_Position FTC::Positions(const std::vector<uint8_t>& data, int index)
{
    FTC_Position position;
    position.Pattern = StructByte(data, 212 + static_cast<size_t>(index) * 2);
    position.Transposition = static_cast<int8_t>(StructByte(data, 212 + static_cast<size_t>(index) * 2 + 1));
    return position;
}

bool FTC2VTM::Initialize(const std::vector<uint8_t>& data, VTM& vtm)
{
    _ftc = FTC::FromBytes(data);
    _vtm = &vtm;

    bool result = true;
    bool quit = false;
    int i, j, k, l, jl, nb, n, tmp, len, zo;

    // Move(FTC.FTC_MusicName[8], _vtm.Title[1], 42);
    // (kept as Latin-1 chars until the C# string operations are done)
    std::string title(_ftc.MusicName.begin() + 8, _ftc.MusicName.begin() + 8 + 42);
    std::string author;

    // Detect FTC version
    if ((At(data, 0x32) != 0x3b) && (At(data, 0x32) < 4))
        _vtm->NoteTable = static_cast<NoteTableType>(At(data, 0x32));
    else
        _vtm->NoteTable = NoteTableType::SoundTracker;

    title = Trim(title);

    if (title.length() > 32) {
        author = title.substr(32);
        title = title.substr(0, 32);
    }

    _vtm->Title = Latin1ToUtf8(title);
    _vtm->Author = Latin1ToUtf8(author);

    _vtm->InitialDelay = _ftc.Delay;
    _vtm->Positions.Loop = _ftc.Loop_Position;

    for (i = 0; i < 256; i++)
        _vtm->Positions.Value[i] = 0;

    for (i = 0; i < 16; i++)
        _vtm->Ornaments[i] = nullptr;

    for (i = 1; i < 32; i++)
        _vtm->Samples[i] = nullptr;

    for (i = 0; i <= MaxPatternIndex; i++)
        _vtm->Patterns[i] = nullptr;

    for (i = 0; i < 33; i++)
        _orns[i] = -1;

    for (i = 0; i < 32; i++)
        _sams[i] = -1;

    _nOrns = 0;
    _nSams = 0;
    _patMax = 0;
    _pos = 0;

    while ((_pos < 256) && (FTC::Positions(data, _pos).Pattern != 255)) {
        _cPat.Numb = FTC::Positions(data, _pos).Pattern;
        _cPat.Trans = FTC::Positions(data, _pos).Transposition;
        j = _patMax;

        for (i = 0; i < _patMax; i++) {
            if ((_pats[i].Numb == _cPat.Numb) && (_pats[i].Trans == _cPat.Trans)) {
                j = i;
                break;
            }
        }

        if (j == _patMax) {
            _patMax++;
            _pats.at(j) = _cPat;  // throws for the 86th distinct pattern, as C# did
        }

        _vtm->Positions.Value[_pos] = j;
        _pos++;

        if (_vtm->Patterns[j] == nullptr) {
            _vtm->Patterns[j] = std::make_unique<Pattern>();
            Pattern& pattern = *_vtm->Patterns[j];

            for (k = 0; k < 3; k++) {
                _tsStep[k] = 0;
                _prevOrn[k] = 0;
                _skipCounter[k] = 0;
            }

            // Move(FTC.Index[FTC.FTC_PatternsPointer + 6 * CPat.Numb], ChPtr, 6);
            // (Buffer.BlockCopy: all 6 bytes or throw)
            int chAddr = _ftc.PatternsPointer + 6 * _cPat.Numb;
            At(data, chAddr + 5);

            for (k = 0; k < 3; k++)
                _chPtr[k] = ToUInt16(data, chAddr + k * 2);

            _ns = 0;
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

                if (i >= 0)
                    pattern.Lines[i].Noise = static_cast<uint8_t>(_ns);

                i++;
            }

            pattern.Length = i;
        }
    }

    _vtm->Positions.Length = _pos;

    if (_vtm->Positions.Loop >= _pos)
        _vtm->Positions.Loop = _pos - 1;

    zo = 0;

    for (i = 0; i < 33; i++) {
        l = _orns[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Ornaments.size()))) {
            j = _ftc.OrnamentsPointers[i] + 3;
            jl = j + At(data, j - 2) * 2;
            len = j + (At(data, j - 1) + 1) * 2;
            k = nb = n = 0;

            do {
                do {
                    tmp = n;

                    if ((At(data, j) & 64) != 0) {
                        n += static_cast<int8_t>(At(data, j + 1));

                        if ((n < -0x5F) || (n > 0x5F))
                            break;
                    } else {
                        n = At(data, j + 1);
                    }

                    if (j == jl)
                        nb = tmp;

                    k++;
                    j += 2;

                    if (k == MaxOrnamentLength)
                        break;
                } while (j < len);

                j = jl;
            } while ((k != MaxOrnamentLength) && (n != nb) && (n >= -0x5F) && (n <= 0x5F));

            if ((k == 1) && (n == 0)) {
                zo = l;
                _orns[i] = -1;
                break;
            }
        }
    }

    if (zo == 0) {
        if (_nOrns == 16) {
            for (i = 0; i < 33; i++) {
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
        for (i = 0; i < 33; i++) {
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

    for (i = 0; i < 33; i++) {
        l = _orns[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Ornaments.size()))) {
            _vtm->Ornaments.at(l) = std::make_unique<Ornament>();
            Ornament& ornament = *_vtm->Ornaments[l];
            ornament.Loop = 0;

            j = _ftc.OrnamentsPointers[i] + 3;
            jl = j + At(data, j - 2) * 2;
            len = j + (At(data, j - 1) + 1) * 2;
            k = nb = n = 0;

            do {
                do {
                    tmp = n;

                    if ((At(data, j) & 64) != 0) {
                        n += static_cast<int8_t>(At(data, j + 1));

                        if ((n < -0x5F) || (n > 0x5F))
                            break;
                    } else {
                        n = At(data, j + 1);
                    }

                    if (j == jl) {
                        ornament.Loop = k;
                        nb = tmp;
                    }

                    k++;

                    ornament.Offsets[k - 1] = static_cast<int8_t>(n);
                    j += 2;

                    if (k == MaxOrnamentLength)
                        break;
                } while (j < len);

                j = jl;
            } while ((k != MaxOrnamentLength) && (n != nb) && (n >= -0x5F) && (n <= 0x5F));

            ornament.Length = k;
        }
    }

    for (i = 0; i < 32; i++) {
        l = _sams[i];

        if ((l > 0) && (l <= static_cast<int>(_vtm->Samples.size()))) {
            j = _ftc.SamplesPointers[i] + 3;

            if ((At(data, j - 2) > MaxSampleLength - 1) || (At(data, j - 1) + 1 > MaxSampleLength))
                continue;

            _vtm->Samples.at(l) = std::make_unique<Sample>();
            Sample& sample = *_vtm->Samples[l];
            sample.Loop = At(data, j - 2);
            sample.Length = static_cast<uint8_t>(At(data, j - 1) + 1);

            for (k = 0; k < sample.Length; k++) {
                SampleTick& tick = sample.Ticks[k];
                tick = SampleTick{};
                tick.Mixer_Noise = (At(data, j + k * 5) & 64) == 0;

                if (tick.Mixer_Noise) {
                    tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(At(data, j + k * 5) & 31);

                    if ((tick.Add_to_Envelope_or_Noise & 0x10) != 0)
                        tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(tick.Add_to_Envelope_or_Noise | 0xF0);

                    tick.Envelope_or_Noise_Accumulation = static_cast<int8_t>(At(data, j + k * 5)) < 0;
                }

                // _vtm.Samples[l].Items[k].Add_to_Ton := WordPtr(@FTC.Index[j + k * 5 + 1]) ^ and $FFF;
                tick.AddToTone = static_cast<int16_t>(ToUInt16(data, j + k * 5 + 1) & 0xFFF);

                if ((tick.AddToTone & 0x800) != 0)
                    tick.AddToTone = static_cast<int16_t>(tick.AddToTone | 0xF000);

                tick.Ton_Accumulation = static_cast<int8_t>(At(data, j + k * 5 + 2)) < 0;
                tick.Mixer_Ton = (At(data, j + k * 5 + 2) & 64) == 0;

                if ((At(data, j + k * 5 + 3) & 32) != 0) {
                    tick.Amplitude_Sliding = true;
                    tick.Amplitude_Slide_Up = (At(data, j + k * 5 + 3) & 16) == 0;
                }

                tick.Amplitude = static_cast<uint8_t>(At(data, j + k * 5 + 3) & 15);
                tick.Envelope_Enabled = (At(data, j + k * 5 + 3) & 64) != 0;

                if (!tick.Mixer_Noise && tick.Envelope_Enabled) {
                    tick.Envelope_or_Noise_Accumulation = static_cast<int8_t>(At(data, j + k * 5 + 3)) < 0;
                    tick.Add_to_Envelope_or_Noise =
                        static_cast<int8_t>(-static_cast<int8_t>(At(data, j + k * 5 + 4)));
                }
            }
        }
    }

    return result;
}

void FTC2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum)
{
    bool quit = false;
    int8_t exxAF = 2;
    int a;
    int i;
    uint8_t nt;
    int quitCounter = 0;
    Line& line = _vtm->Patterns[patNum]->Lines[lnNum];
    ChannelLine& channel = line.Channel[chNum];

    do {
        if (++quitCounter > 65536 * 2)
            return;

        uint8_t c = At(data, _chPtr[chNum]);

        if (c <= 0x1F) {
            a = c;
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

            channel.Sample = static_cast<uint8_t>(i);
        } else if (c >= 0x20 && c <= 0x2F) {
            i = c - 0x20;

            if (i == 0)
                i = 1;

            channel.Volume = static_cast<int8_t>(i);
        } else if (c == 0x30) {
            channel.Note = -2;
            _skipCounter[chNum] = 0;
            quit = true;
        } else if (c >= 0x31 && c <= 0x3E) {
            channel.Envelope = static_cast<uint8_t>(c - 0x30);
            channel.Ornament = static_cast<uint8_t>(_prevOrn[chNum]);
            _chPtr[chNum]++;
            // _vtm.Patterns[PatNum].Items[LnNum].Envelope := WordPtr(@FTC.Index[ChPtr[ChNum]]) ^;
            line.Envelope = ToUInt16(data, _chPtr[chNum]);
            _chPtr[chNum]++;
        } else if (c == 0x3F) {
            channel.Envelope = 15;
            channel.Ornament = static_cast<uint8_t>(_prevOrn[chNum]);
        } else if (c >= 0x40 && c <= 0x5F) {
            _skipCounter[chNum] = static_cast<int8_t>(c - 0x40);
            exxAF = 1;
            quit = true;
        } else if (c >= 0x60 && c <= 0xCB) {
            nt = static_cast<uint8_t>(c + _cPat.Trans - 0x60);

            if (nt > 0x5F)
                nt = 0x5F;

            channel.Note = static_cast<int8_t>(nt);
            _skipCounter[chNum] = 0;
            quit = true;
        } else if (c >= 0xCC && c <= 0xEC) {
            a = c - 0xCC;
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
            channel.Ornament = static_cast<uint8_t>(i);

            if (channel.Envelope == 0)
                channel.Envelope = 15;
        } else if (c == 0xED) {
            exxAF = 1;
            _chPtr[chNum]++;
            // i := smallint(WordPtr(@FTC.Index[ChPtr[ChNum]])^);
            i = static_cast<int16_t>(ToUInt16(data, _chPtr[chNum]));

            if (i >= 0) {
                channel.AdditionalCommand.Number = 1;
                channel.AdditionalCommand.Parameter = static_cast<uint8_t>(i & 255);
            } else {
                channel.AdditionalCommand.Number = 2;
                channel.AdditionalCommand.Parameter = static_cast<uint8_t>(-i & 255);
            }

            channel.AdditionalCommand.Delay = 1;
            _chPtr[chNum]++;
        } else if (c == 0xEE) {
            exxAF = 0;
            _chPtr[chNum]++;
            _tsStep[chNum] = static_cast<int8_t>(At(data, _chPtr[chNum]));
        } else if (c == 0xEF) {
            _chPtr[chNum]++;
            _ns = At(data, _chPtr[chNum]);
        } else {
            channel.AdditionalCommand.Number = 11;
            _chPtr[chNum]++;
            channel.AdditionalCommand.Parameter = At(data, _chPtr[chNum]);
        }

        _chPtr[chNum]++;
    } while (!quit);

    if (exxAF == 0) {
        channel.AdditionalCommand.Number = 3;
        channel.AdditionalCommand.Delay = 1;
        channel.AdditionalCommand.Parameter = static_cast<uint8_t>(_tsStep[chNum]);
    }
}

} // namespace vt
