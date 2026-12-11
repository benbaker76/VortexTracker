// libvt: Fuxoft AY Language (.fxm) to VTM converter (port of
// LibVT/Modules/FXM2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/FXM2VTM.h"

#include "vt/VTM.h"

#include <memory>
#include <stdexcept>

namespace vt {

namespace {

// data[i] as C# did it: an index outside the array throws (C#
// IndexOutOfRangeException, never caught by the callers).
uint8_t At(const std::vector<uint8_t>& data, int64_t i)
{
    if (i < 0 || i >= static_cast<int64_t>(data.size()))
        throw std::out_of_range("FXM2VTM: read outside the module");
    return data[static_cast<size_t>(i)];
}

// BitConverter.ToUInt16(data, i)
uint16_t ToUInt16(const std::vector<uint8_t>& data, int64_t i)
{
    return static_cast<uint16_t>(At(data, i) | (At(data, i + 1) << 8));
}

// stack[index] of one of the C# ushort[] stacks (Stek, fxms1..3): popping an
// empty one threw IndexOutOfRangeException.
uint16_t& StackAt(std::vector<uint16_t>& stack, int index)
{
    if (index < 0 || index >= static_cast<int>(stack.size()))
        throw std::out_of_range("FXM2VTM: FXM stack underflow");
    return stack[static_cast<size_t>(index)];
}

// One channel of the walk GetTime and LoopFound make through the song.
template <typename Counter>
struct WalkChannel {
    uint32_t J = 0;
    Counter A = 1;
    bool F7 = false;
    bool F6 = false;
    uint16_t JJ = 0;  // GetTime only: j11, j22, j33
    std::vector<uint16_t> Fxms;
};

} // namespace

bool FXM2VTM::Initialize(const std::vector<uint8_t>& data, int zxAddr, int tm, int andSix,
                         const std::string& songName, const std::string& authorName, VTM& vtm)
{
    _zxAddr = zxAddr;
    _tm = tm;
    _amadAndSix = andSix;
    _vtm = &vtm;

    bool result = true;
    bool flg;
    int i, j, k, tmp, ov;

    _lp = 0;
    _patSz = 64;

    if (_tm == 0)
        GetTime(data);

    tmp = 0;

    if (_tm < 0) {
        _tm = -_tm;
        tmp = 1;
    }

    for (i = 0; i < 3; i++) {
        // Address_In_Pattern := WordPtr(@FXM.Index[ZXAddr + i * 2])^;
        _chParams[i].AddressInPattern = ToUInt16(data, _zxAddr + i * 2);
        _chParams[i].Stek.clear();
        _chParams[i].FXM_Mixer = 8;
        _chParams[i].Transposit = 0;
        _chParams[i].SamplePointer = 0;
        _chParams[i].OrnamentPointer = 0;
    }

    _instruments.assign(1, Instrument{});
    _instruments[0].SamplePtr = 0;
    _instruments[0].OrnPtr = 0;
    _instruments[0].Mixer = 8;
    _instruments[0].SamNum = 0;
    _instruments[0].OrnNum = 0;
    _maxInstr = 0;

    for (i = 1; i < 256; i++)
        _skipFreqs[i] = 0;

    _ntCorr = -1;
    _tick = 0;

    do {
        for (j = 0; j < 3; j++) {
            ChParams& ch = _chParams[j];

            do {
                uint8_t c = At(data, ch.AddressInPattern);

                if (c <= 0x7F) {
                    if (c - 1 + ch.Transposit == 0)
                        _ntCorr = 0;

                    ch.AddressInPattern++;
                    i = At(data, ch.AddressInPattern);

                    if (i != 0)
                        _skipFreqs[i]++;

                    ch.AddressInPattern++;
                    flg = false;

                    for (i = 0; i <= _maxInstr; i++) {
                        if ((_instruments[i].SamplePtr == ch.SamplePointer) &&
                            (_instruments[i].OrnPtr == ch.OrnamentPointer) &&
                            (_instruments[i].Mixer == ch.FXM_Mixer)) {
                            flg = true;
                            break;
                        }
                    }

                    if (!flg) {
                        _maxInstr++;
                        _instruments.resize(static_cast<size_t>(_maxInstr) + 1);
                        _instruments[_maxInstr].SamplePtr = ch.SamplePointer;
                        _instruments[_maxInstr].OrnPtr = ch.OrnamentPointer;
                        _instruments[_maxInstr].Mixer = ch.FXM_Mixer;
                        _instruments[_maxInstr].SamNum = 0;
                        _instruments[_maxInstr].OrnNum = 0;
                    }

                    break;
                } else if (c == 0x80) {
                    // Address_In_Pattern := WordPtr(@Index[Address_In_Pattern + 1])^;
                    ch.AddressInPattern = ToUInt16(data, ch.AddressInPattern + 1);
                } else if (c == 0x81) {
                    ch.Stek.push_back(static_cast<uint16_t>(ch.AddressInPattern + 3));
                    // Address_In_Pattern := WordPtr(@Index[Address_In_Pattern + 1])^
                    ch.AddressInPattern = ToUInt16(data, ch.AddressInPattern + 1);
                } else if (c == 0x82) {
                    i = static_cast<int>(ch.Stek.size());
                    ch.Stek.resize(static_cast<size_t>(i) + 2);
                    ch.AddressInPattern++;
                    ch.Stek[i] = At(data, ch.AddressInPattern);
                    ch.AddressInPattern++;
                    ch.Stek[i + 1] = ch.AddressInPattern;
                } else if (c == 0x83) {
                    i = static_cast<int>(ch.Stek.size());
                    StackAt(ch.Stek, i - 2)--;

                    if ((ch.Stek[i - 2] & 255) != 0) {
                        ch.AddressInPattern = StackAt(ch.Stek, i - 1);
                    } else {
                        ch.Stek.resize(static_cast<size_t>(i) - 2);
                        ch.AddressInPattern++;
                    }
                } else if (c == 0x84) {
                    ch.AddressInPattern++;
                    // PlParams.FXM.Noise_Base := Index[Address_In_Pattern];
                    ch.AddressInPattern++;
                } else if (c == 0x85) {
                    ch.AddressInPattern++;
                    ch.FXM_Mixer = static_cast<uint8_t>(At(data, ch.AddressInPattern) & 9);
                    ch.AddressInPattern++;
                } else if (c == 0x86) {
                    ch.AddressInPattern++;
                    // OrnamentPointer := WordPtr(@Index[Address_In_Pattern])^;
                    ch.OrnamentPointer = ToUInt16(data, ch.AddressInPattern);
                    ch.AddressInPattern = static_cast<uint16_t>(ch.AddressInPattern + 2);
                } else if (c == 0x87) {
                    ch.AddressInPattern++;
                    // SamplePointer := WordPtr(@Index[Address_In_Pattern])^;
                    ch.SamplePointer = ToUInt16(data, ch.AddressInPattern);
                    ch.AddressInPattern = static_cast<uint16_t>(ch.AddressInPattern + 2);
                } else if (c == 0x88) {
                    ch.AddressInPattern++;
                    ch.Transposit = static_cast<int8_t>(At(data, ch.AddressInPattern));
                    ch.AddressInPattern++;
                } else if (c == 0x89) {
                    i = static_cast<int>(ch.Stek.size());
                    ch.AddressInPattern = StackAt(ch.Stek, i - 1);
                    ch.Stek.resize(static_cast<size_t>(i) - 1);
                } else if (c == 0x8A) {
                    ch.AddressInPattern++;
                } else if (c == 0x8B) {
                    // b0e := True;
                    // b1e := False
                    ch.AddressInPattern++;
                } else if (c == 0x8C) {
                    // b0e := False;
                    // b1e := False
                    ch.AddressInPattern = static_cast<uint16_t>(ch.AddressInPattern + 3);
                } else if (c == 0x8D) {
                    ch.AddressInPattern++;
                    // PlParams.FXM.Noise_Base :=
                    // (PlParams.FXM.Noise_Base + Index[Address_In_Pattern])
                    // and PlParams.FXM.amad_andsix;
                    ch.AddressInPattern++;
                } else if (c == 0x8E) {
                    ch.AddressInPattern++;
                    ch.Transposit = static_cast<int8_t>(ch.Transposit + At(data, ch.AddressInPattern));
                    ch.AddressInPattern++;
                } else if (c == 0x8F) {
                    ch.Stek.push_back(static_cast<uint16_t>(ch.Transposit));
                    ch.AddressInPattern++;
                } else if (c == 0x90) {
                    i = static_cast<int>(ch.Stek.size());
                    ch.Transposit = static_cast<int8_t>(StackAt(ch.Stek, i - 1));
                    ch.Stek.resize(static_cast<size_t>(i) - 1);
                    ch.AddressInPattern++;
                } else {
                    ch.AddressInPattern++;
                }
            } while (true);
        }

        _tick++;
    } while (_tick != _tm);

    _delay = 1;
    _tick = _skipFreqs[1];

    for (i = 2; i < 256; i++) {
        if (_skipFreqs[i] > _tick) {
            _delay = i;
            _tick = _skipFreqs[i];
        }
    }

    FxmParamsEventArgs e;
    e.Length = tmp == 0 ? _tm : 0;
    e.LoopInterrupt = tmp == 0 ? _lp : 0;
    e.InitialTempo = _delay;
    e.PatternSize = _patSz;
    e.GlobalTranspose = _ntCorr;
    e.AmadAndSix = _amadAndSix;

    // AppEvents.SendEvent(EventType.FXMDialog, e);
    if (FXMDialog)
        FXMDialog(e);

    _tm = e.Length;               // Length
    _lp = e.LoopInterrupt;        // Loop interrupt
    _delay = e.InitialTempo;      // Initial tempo (5)
    _patSz = e.PatternSize;       // Pattern size (64)
    _ntCorr = e.GlobalTranspose;  // Global transpose (-1)
    _amadAndSix = e.AmadAndSix;   // amad_andsix (31)

    _maxSam = 0;
    _maxOrn = 0;

    for (i = 1; i <= _maxInstr; i++) {
        j = 0;
        flg = false;
        _samCnt = 1;
        _samLoop = _ornLoop = 255;
        _ornLen = _samLen = _vol = 0;
        ov = 0;
        tmp = _instruments[i].Mixer;

        _samAddr = _instruments[i].SamplePtr;
        _ornAddr = _instruments[i].OrnPtr;

        while (j < MaxSampleLength) {
            _virtualSample[j].CAddr = _samAddr;
            _virtualSample[j].ST = SampleTick{};
            _virtualSample[j].ST.Ton_Accumulation = true;
            _virtualOrnament[j].CAddr = _ornAddr;

            if (_samAddr != 0) {
                _samCnt--;

                if (_samCnt == 0) {
                    do {
                        uint8_t c = At(data, _samAddr);

                        if (c <= 0x1D) {
                            _vol = c;
                            _virtualSample[j].ST.Amplitude = static_cast<uint8_t>(_vol);
                            _samAddr++;
                            _samCnt = At(data, _samAddr);
                            _samAddr++;
                            break;
                        } else if (c == 0x80) {
                            // SamAddr := WordPtr(@Index[SamAddr + 1])^;
                            _samAddr = ToUInt16(data, _samAddr + 1);
                            _samLen = j;

                            for (k = 0; k < j; k++) {
                                if (_virtualSample[k].CAddr == _samAddr) {
                                    _samLoop = k;
                                    break;
                                }
                            }
                        } else {
                            _vol = c - 0x32;
                            _virtualSample[j].ST.Amplitude = static_cast<uint8_t>(_vol);
                            _samAddr++;
                            _samCnt = 1;
                            break;
                        }
                    } while (true);
                } else {
                    _virtualSample[j].ST.Amplitude = static_cast<uint8_t>(_vol);
                }
            } else {
                _virtualSample[j].ST.Amplitude = 0;
            }

            if (_ornAddr != 0) {
                bool quit = false;

                do {
                    switch (At(data, _ornAddr)) {
                    case 0x80:
                        // OrnAddr := WordPtr(@Index[OrnAddr + 1])^;
                        _ornAddr = ToUInt16(data, _ornAddr + 1);
                        _ornLen = j;

                        for (k = 0; k < j; k++) {
                            if (_virtualOrnament[k].CAddr == _ornAddr) {
                                _ornLoop = k;
                                break;
                            }
                        }
                        break;
                    case 0x82:
                        _ornAddr++;
                        flg = true;
                        break;
                    case 0x83:
                        _ornAddr++;
                        flg = false;
                        break;
                    case 0x84:
                        _ornAddr++;
                        tmp ^= 9;
                        break;
                    default:
                        if (flg) {
                            ov += static_cast<int8_t>(At(data, _ornAddr));
                            _virtualOrnament[j].OT = static_cast<int8_t>(ov);
                        } else {
                            _virtualOrnament[j].OT = static_cast<int8_t>(ov);
                            _virtualSample[j].ST.AddToTone = static_cast<int8_t>(At(data, _ornAddr));
                        }
                        _ornAddr++;
                        quit = true;
                        break;
                    }
                } while (!quit);
            } else {
                _virtualOrnament[j].OT = 0;
                _virtualSample[j].ST.AddToTone = 0;
            }

            _virtualSample[j].ST.Mixer_Ton = (tmp & 1) == 0;
            _virtualSample[j].ST.Mixer_Noise = (tmp & 8) == 0;
            j++;
        }

        if (_samLen == 0)
            _samLen = MaxSampleLength;

        if (_samLoop == 255) {
            _samLoop = _samLen - 1;
            _virtualSample[_samLoop].ST.Ton_Accumulation = false;
        }

        if (_ornLen == 0)
            _ornLen = MaxOrnamentLength;

        if (_ornLoop == 255)
            _ornLoop = _ornLen - 1;

        flg = false;

        for (j = 0; j < _ornLen; j++) {
            if (_virtualOrnament[j].OT != 0) {
                flg = true;
                break;
            }
        }

        if (flg) {
            flg = false;

            for (k = 1; k <= _maxOrn; k++) {
                const Ornament& ornament = *_vtm->Ornaments[k];
                flg = (ornament.Length == _ornLen) && (ornament.Loop == _ornLoop);

                if (flg) {
                    for (j = 0; j < _ornLen; j++) {
                        flg = ornament.Offsets[j] == _virtualOrnament[j].OT;

                        if (!flg)
                            break;
                    }
                }

                if (flg) {
                    _instruments[i].OrnNum = static_cast<uint8_t>(k);
                    break;
                }
            }

            if (!flg && (_maxOrn < 15)) {
                _maxOrn++;
                _instruments[i].OrnNum = static_cast<uint8_t>(_maxOrn);
                _vtm->Ornaments[_maxOrn] = std::make_unique<Ornament>();
                Ornament& ornament = *_vtm->Ornaments[_maxOrn];
                ornament.Loop = _ornLoop;
                ornament.Length = _ornLen;

                for (j = 0; j < _ornLen; j++)
                    ornament.Offsets[j] = _virtualOrnament[j].OT;
            }
        }

        flg = false;

        for (k = 1; k <= _maxSam; k++) {
            if (_vtm->Samples[k] == nullptr)
                throw std::runtime_error("FXM2VTM: null sample");

            const Sample& sample = *_vtm->Samples[k];
            flg = (sample.Length == _samLen) && (sample.Loop == _samLoop);

            if (flg) {
                for (j = 0; j < _samLen; j++) {
                    const SampleTick& t = sample.Ticks[j];
                    const SampleTick& v = _virtualSample[j].ST;
                    flg = (t.AddToTone == v.AddToTone) && (t.Amplitude == v.Amplitude) &&
                          (t.Mixer_Ton == v.Mixer_Ton) && (t.Mixer_Noise == v.Mixer_Noise);

                    if (!flg)
                        break;
                }
            }

            if (flg) {
                _instruments[i].SamNum = static_cast<uint8_t>(k);
                break;
            }
        }

        if (!flg && (_maxSam < 31)) {
            _maxSam++;
            _instruments[i].SamNum = static_cast<uint8_t>(_maxSam);

            if ((_samLoop > MaxSampleLength - 1) || (_samLen > MaxSampleLength))
                continue;

            _vtm->Samples[_maxSam] = std::make_unique<Sample>();
            Sample& sample = *_vtm->Samples[_maxSam];
            sample.Loop = static_cast<uint8_t>(_samLoop);
            sample.Length = static_cast<uint8_t>(_samLen);

            // C# shared the tick objects with _virtualSample; they are
            // replaced, not changed, before the next instrument, so copies
            // are the same.
            for (j = 0; j < _samLen; j++)
                sample.Ticks[j] = _virtualSample[j].ST;
        }
    }

    _vtm->InitialDelay = static_cast<uint8_t>(_delay);
    _vtm->NoteTable = NoteTableType::SoundTracker;
    _vtm->Title = songName;
    _vtm->Author = authorName;

    _vpLen = _delay * _patSz;

    // C#'s Array.Resize threw for a negative length; for 0 (a tempo or
    // pattern size of 0 from the dialog) its loop below never ended.
    if (_vpLen <= 0)
        throw std::invalid_argument("FXM2VTM: InitialTempo and PatternSize must be > 0");

    _virtualPattern.resize(static_cast<size_t>(_vpLen));

    _noiseBase = 0;

    for (i = 0; i < 3; i++) {
        // Address_In_Pattern := WordPtr(@FXM.Index[ZXAddr + i * 2])^;
        _chParams[i].AddressInPattern = ToUInt16(data, _zxAddr + i * 2);
        _chParams[i].Transposit = 0;
        _chParams[i].NoteSkipCounter = 1;
        _chParams[i].PrevOrn = 255;
        _chParams[i].PrevSam = 255;
        _chParams[i].SamplePointer = 0;
        _chParams[i].OrnamentPointer = 0;
        _chParams[i].FXM_Mixer = 8;
        _chParams[i].PrevNote = 255;
        _chParams[i].B0e = false;
        _chParams[i].B1e = false;
        _chParams[i].Stek.clear();
    }

    // _vtm.Patterns[_pat] with C#'s checks: an index outside the array threw
    // IndexOutOfRangeException, a missing pattern NullReferenceException.
    auto pat = [this]() -> Pattern& {
        if (_pat < 0 || _pat >= static_cast<int>(_vtm->Patterns.size()))
            throw std::out_of_range("FXM2VTM: pattern index outside VTM.Patterns");

        if (_vtm->Patterns[_pat] == nullptr)
            throw std::runtime_error("FXM2VTM: null pattern");

        return *_vtm->Patterns[_pat];
    };

    _pat = -1;
    _line2 = _patSz;
    _curDelay = _delay;
    _tick = 0;

    while (_pat < MaxPatternCount) {
        if (_tick >= _tm) {
            pat().Length = _line2;
            _pat++;
            break;
        }

        for (i = 0; i < _vpLen; i++) {
            _virtualPattern[i].Envelope = 0;

            for (j = 0; j < 3; j++)
                _virtualPattern[i].Channel[j] = ChannelLine{};
        }

        _line = 0;

        while (_line < _vpLen) {
            for (j = 0; j < 3; j++)
                PatternInterpreter(data, j);

            _virtualPattern[_line].Noise = _noiseBase;
            _line++;
        }

        _line = 0;

        while ((_pat < MaxPatternCount) && (_line < _vpLen) && (_tick < _tm)) {
            while (_line2 >= _patSz) {
                _line2 -= _patSz;
                _pat++;

                if (_pat >= MaxPatternCount)
                    break;

                ClearPat();
            }

            if ((_tick != 0) && (_line2 != 0) && (_tick == _lp)) {
                pat().Length = _line2;
                _line2 = 0;
                _pat++;

                if (_pat >= MaxPatternCount)
                    break;

                _vtm->Positions.Loop = _pat;
                ClearPat();
            }

            if (_pat >= MaxPatternCount)
                break;

            Line& line = pat().Lines.at(static_cast<size_t>(_line2));

            for (j = 0; j < 3; j++)
                line.Channel[j] = _virtualPattern[_line].Channel[j];

            _ns = _virtualPattern[_line].Noise;
            line.Noise = _ns;
            _minSkip = 0;

            do {
                _line++;
                _tick++;
                _minSkip++;
                flg = _line >= _vpLen;

                if (!flg) {
                    for (j = 0; j < 3; j++) {
                        if (_virtualPattern[_line].Channel[j].Note != -1) {
                            flg = true;
                            break;
                        }
                    }
                }

                if (!flg) {
                    for (j = 0; j < 3; j++) {
                        if (_virtualPattern[_line].Channel[j].Envelope == 15) {
                            flg = true;
                            break;
                        }
                    }
                }

                if (!flg) {
                    for (j = 0; j < 3; j++) {
                        if (_virtualPattern[_line].Channel[j].Ornament != 0) {
                            flg = true;
                            break;
                        }
                    }
                }

                if (!flg)
                    flg = _virtualPattern[_line].Noise != _ns;
            } while (!flg);

            if (_delay > _minSkip) {
                i = _minSkip;
            } else {
                i = _tick % _delay;

                if (i == 0)
                    i = _delay;

                _line -= _minSkip - i;
                _tick -= _minSkip - i;
            }

            if ((i != _curDelay) || (_line2 == 0)) {
                _curDelay = i;
                line.Channel[0].AdditionalCommand.Number = 11;
                line.Channel[0].AdditionalCommand.Parameter = static_cast<uint8_t>(i);
            }

            _line2++;
        }
    }

    _vtm->Positions.Length = _pat;

    for (i = 0; i < _pat; i++)
        _vtm->Positions.Value[i] = i;

    result = _delay == 0;

    return result;
}

bool FXM2VTM::LoopFound(const std::vector<uint8_t>& data, uint16_t j11, uint16_t j22, uint16_t j33)
{
    std::array<WalkChannel<uint8_t>, 3> ch;
    int tr;

    // j1:= WordPtr(@FXM.Index[ZXAddr]) ^;
    // j2:= WordPtr(@FXM.Index[ZXAddr + 2]) ^;
    // j3:= WordPtr(@FXM.Index[ZXAddr + 4]) ^;
    for (int n = 0; n < 3; n++)
        ch[n].J = ToUInt16(data, _zxAddr + n * 2);

    tr = 0;

    auto atLoop = [&]() { return (ch[0].J == j11) && (ch[1].J == j22) && (ch[2].J == j33); };

    do {
        if (atLoop()) {
            _lp = tr;
            return true;
        }

        for (int n = 0; n < 3; n++) {
            WalkChannel<uint8_t>& c = ch[n];
            c.A--;

            if (c.A == 0) {
                c.F7 = false;
                c.F6 = false;

                do {
                    uint8_t v = At(data, c.J);

                    if (v <= 0x7F || v >= 0x8F) {
                        c.J++;
                        c.A = At(data, c.J);
                        c.J++;
                        break;
                    } else if (v == 0x80) {
                        // j1 := WordPtr(@FXM.Index[j1 + 1])^;
                        c.J = ToUInt16(data, static_cast<int64_t>(c.J) + 1);
                        c.F7 = true;
                    } else if (v == 0x81) {
                        c.Fxms.push_back(static_cast<uint16_t>(c.J + 3));
                        // j1 := WordPtr(@FXM.Index[j1 + 1])^
                        c.J = ToUInt16(data, static_cast<int64_t>(c.J) + 1);
                    } else if (v == 0x82) {
                        if (atLoop()) {
                            _lp = tr;
                            return true;
                        }

                        size_t k = c.Fxms.size();
                        c.Fxms.resize(k + 2);
                        c.J++;
                        c.Fxms[k] = At(data, c.J);
                        c.J++;
                        c.Fxms[k + 1] = static_cast<uint16_t>(c.J);
                    } else if (v == 0x83) {
                        int k = static_cast<int>(c.Fxms.size());
                        StackAt(c.Fxms, k - 2)--;

                        if ((c.Fxms[k - 2] & 255) != 0) {
                            c.J = StackAt(c.Fxms, k - 1);
                            c.F6 = true;
                        } else {
                            c.Fxms.resize(static_cast<size_t>(k) - 2);
                            c.J++;
                        }
                    } else if (v == 0x84 || v == 0x85 || v == 0x88 || v == 0x8D || v == 0x8E) {
                        c.J += 2;
                    } else if (v == 0x86 || v == 0x87 || v == 0x8C) {
                        c.J += 3;
                    } else if (v == 0x89) {
                        int k = static_cast<int>(c.Fxms.size());
                        c.J = StackAt(c.Fxms, k - 1);
                        c.Fxms.resize(static_cast<size_t>(k) - 1);
                    } else if (v == 0x8A || v == 0x8B) {
                        c.J++;
                    }
                } while (true);
            }
        }

        tr++;
    } while (!((ch[0].F7 && (ch[1].F7 || ch[1].F6) && (ch[2].F7 || ch[2].F6)) ||
               ((ch[0].F7 || ch[0].F6) && ch[1].F7 && (ch[2].F7 || ch[2].F6)) ||
               ((ch[0].F7 || ch[0].F6) && (ch[1].F7 || ch[1].F6) && ch[2].F7)));

    return false;
}

void FXM2VTM::GetTime(const std::vector<uint8_t>& data)
{
    std::array<WalkChannel<int8_t>, 3> ch;

    // j1:= WordPtr(@Index[ZXAddr]) ^;
    // j2:= WordPtr(@Index[ZXAddr + 2]) ^;
    // j3:= WordPtr(@Index[ZXAddr + 4]) ^;
    for (int n = 0; n < 3; n++)
        ch[n].J = ToUInt16(data, _zxAddr + n * 2);

    do {
        for (int n = 0; n < 3; n++) {
            WalkChannel<int8_t>& c = ch[n];
            c.A--;

            if (c.A == 0) {
                c.F7 = false;
                c.F6 = false;

                do {
                    uint8_t v = At(data, c.J);

                    if (v <= 0x7F || v >= 0x8F) {
                        c.J++;
                        c.A = static_cast<int8_t>(At(data, c.J));
                        c.J++;
                        break;
                    } else if (v == 0x80) {
                        // j1 := WordPtr(@Index[j1 + 1])^;
                        c.J = ToUInt16(data, static_cast<int64_t>(c.J) + 1);
                        c.JJ = static_cast<uint16_t>(c.J);
                        c.F7 = true;
                    } else if (v == 0x81) {
                        c.Fxms.push_back(static_cast<uint16_t>(c.J + 3));
                        // j1 := WordPtr(@Index[j1 + 1])^;
                        c.J = ToUInt16(data, static_cast<int64_t>(c.J) + 1);
                    } else if (v == 0x82) {
                        size_t k = c.Fxms.size();
                        c.Fxms.resize(k + 2);
                        c.J++;
                        c.Fxms[k] = At(data, c.J);
                        c.J++;
                        c.Fxms[k + 1] = static_cast<uint16_t>(c.J);
                    } else if (v == 0x83) {
                        int k = static_cast<int>(c.Fxms.size());
                        StackAt(c.Fxms, k - 2)--;

                        if ((c.Fxms[k - 2] & 255) != 0) {
                            c.J = StackAt(c.Fxms, k - 1);
                            c.JJ = static_cast<uint16_t>(c.J - 2);
                            c.F6 = true;
                        } else {
                            c.Fxms.resize(static_cast<size_t>(k) - 2);
                            c.J++;
                        }
                    } else if (v == 0x84 || v == 0x85 || v == 0x88 || v == 0x8D || v == 0x8E) {
                        c.J += 2;
                    } else if (v == 0x86 || v == 0x87 || v == 0x8C) {
                        c.J += 3;
                    } else if (v == 0x89) {
                        int k = static_cast<int>(c.Fxms.size());

                        // Only the third channel had this guard in C#.
                        if (n == 2 && k <= 0)
                            return;

                        c.J = StackAt(c.Fxms, k - 1);
                        c.Fxms.resize(static_cast<size_t>(k) - 1);
                    } else if (v == 0x8A || v == 0x8B) {
                        c.J++;
                    }
                } while (true);
            }
        }

        _tm++;

        if (_tm > 180000) {
            _tm = -14999;
            break;
        }
    } while (!(((ch[0].F7 && (ch[1].F7 || ch[1].F6) && (ch[2].F7 || ch[2].F6)) ||
                ((ch[0].F7 || ch[0].F6) && ch[1].F7 && (ch[2].F7 || ch[2].F6)) ||
                ((ch[0].F7 || ch[0].F6) && (ch[1].F7 || ch[1].F6) && ch[2].F7)) &&
               LoopFound(data, ch[0].JJ, ch[1].JJ, ch[2].JJ)));

    _tm--;
}

bool FXM2VTM::PatternInterpreter(const std::vector<uint8_t>& data, int chan)
{
    bool result;
    uint8_t b;
    int i;
    ChParams& ch = _chParams[chan];

    ch.NoteSkipCounter--;

    if (ch.NoteSkipCounter != 0) {
        result = false;
        // GetRegisters(chan)
        return result;
    }

    ChannelLine& channel = _virtualPattern[_line].Channel[chan];

    do {
        uint8_t c = At(data, ch.AddressInPattern);

        if (c <= 0x7F) {
            if (c != 0) {
                ch.Note = static_cast<uint8_t>(c - 1 + ch.Transposit);
                b = static_cast<uint8_t>(ch.Note + _ntCorr);

                if (static_cast<int8_t>(b) < 0)
                    b = 0;
                else if (b > 95)
                    b = 95;

                // Ton := FXM_Table[b];
                // b3e := False;
            } else {
                b = 254;
            }

            if (!ch.B1e || (b == 254) || (ch.PrevNote != b)) {
                ch.PrevNote = b;
                channel.Note = static_cast<int8_t>(b);
            }

            ch.AddressInPattern++;
            ch.NoteSkipCounter = At(data, ch.AddressInPattern);
            ch.AddressInPattern++;

            for (i = 0; i <= _maxInstr; i++) {
                if ((_instruments[i].SamplePtr == ch.SamplePointer) && (_instruments[i].OrnPtr == ch.OrnamentPointer) &&
                    (_instruments[i].Mixer == ch.FXM_Mixer)) {
                    if (_instruments[i].SamNum != ch.PrevSam) {
                        ch.PrevSam = _instruments[i].SamNum;
                        channel.Sample = _instruments[i].SamNum;
                        channel.Note = static_cast<int8_t>(b);
                    }

                    if (_instruments[i].OrnNum != ch.PrevOrn) {
                        ch.PrevOrn = _instruments[i].OrnNum;
                        channel.Ornament = _instruments[i].OrnNum;

                        if (_instruments[i].OrnNum == 0)
                            channel.Envelope = 15;
                    }

                    break;
                }
            }

            if (!ch.B1e) {
                ch.B1e = ch.B0e;
                // Point_In_Sample := SamplePointer;
                // Volume := Index[Point_In_Sample];
                // Inc(Point_In_Sample);
                // Sample_Tik_Counter := Index[Point_In_Sample];
                // Inc(Point_In_Sample);
                // RealGetRegisters(Chan)
                // else
                // GetRegisters(Chan)
            }

            result = true;
            return result;
        } else if (c == 0x80) {
            // Address_In_Pattern := WordPtr(@Index[Address_In_Pattern + 1])^;
            ch.AddressInPattern = ToUInt16(data, ch.AddressInPattern + 1);
        } else if (c == 0x81) {
            ch.Stek.push_back(static_cast<uint16_t>(ch.AddressInPattern + 3));
            // Address_In_Pattern := WordPtr(@Index[Address_In_Pattern + 1])^
            ch.AddressInPattern = ToUInt16(data, ch.AddressInPattern + 1);
        } else if (c == 0x82) {
            i = static_cast<int>(ch.Stek.size());
            ch.Stek.resize(static_cast<size_t>(i) + 2);
            ch.AddressInPattern++;
            ch.Stek[i] = At(data, ch.AddressInPattern);
            ch.AddressInPattern++;
            ch.Stek[i + 1] = ch.AddressInPattern;
        } else if (c == 0x83) {
            i = static_cast<int>(ch.Stek.size());
            StackAt(ch.Stek, i - 2)--;

            if ((ch.Stek[i - 2] & 255) != 0) {
                ch.AddressInPattern = StackAt(ch.Stek, i - 1);
            } else {
                ch.Stek.resize(static_cast<size_t>(i) - 2);
                ch.AddressInPattern++;
            }
        } else if (c == 0x84) {
            ch.AddressInPattern++;
            _noiseBase = At(data, ch.AddressInPattern);
            ch.AddressInPattern++;
        } else if (c == 0x85) {
            ch.AddressInPattern++;
            ch.FXM_Mixer = static_cast<uint8_t>(At(data, ch.AddressInPattern) & 9);
            ch.AddressInPattern++;
        } else if (c == 0x86) {
            ch.AddressInPattern++;
            // OrnamentPointer := WordPtr(@Index[Address_In_Pattern])^;
            ch.OrnamentPointer = ToUInt16(data, ch.AddressInPattern);
            ch.AddressInPattern = static_cast<uint16_t>(ch.AddressInPattern + 2);
        } else if (c == 0x87) {
            ch.AddressInPattern++;
            // SamplePointer := WordPtr(@Index[Address_In_Pattern])^;
            ch.SamplePointer = ToUInt16(data, ch.AddressInPattern);
            ch.AddressInPattern = static_cast<uint16_t>(ch.AddressInPattern + 2);
        } else if (c == 0x88) {
            ch.AddressInPattern++;
            ch.Transposit = static_cast<int8_t>(At(data, ch.AddressInPattern));
            ch.AddressInPattern++;
        } else if (c == 0x89) {
            i = static_cast<int>(ch.Stek.size());
            ch.AddressInPattern = StackAt(ch.Stek, i - 1);
            ch.Stek.resize(static_cast<size_t>(i) - 1);
        } else if (c == 0x8A) {
            ch.AddressInPattern++;
            ch.B0e = true;
            ch.B1e = false;
        } else if (c == 0x8B) {
            ch.AddressInPattern++;
            ch.B0e = false;
            ch.B1e = false;
        } else if (c == 0x8C) {
            ch.AddressInPattern = static_cast<uint16_t>(ch.AddressInPattern + 3);
        } else if (c == 0x8D) {
            ch.AddressInPattern++;
            _noiseBase = static_cast<uint8_t>((_noiseBase + At(data, ch.AddressInPattern)) & _amadAndSix);
            ch.AddressInPattern++;
        } else if (c == 0x8E) {
            ch.AddressInPattern++;
            ch.Transposit = static_cast<int8_t>(ch.Transposit + At(data, ch.AddressInPattern));
            ch.AddressInPattern++;
        } else if (c == 0x8F) {
            ch.Stek.push_back(static_cast<uint16_t>(ch.Transposit));
            ch.AddressInPattern++;
        } else if (c == 0x90) {
            i = static_cast<int>(ch.Stek.size());
            ch.Transposit = static_cast<int8_t>(StackAt(ch.Stek, i - 1));
            ch.Stek.resize(static_cast<size_t>(i) - 1);
            ch.AddressInPattern++;
        } else {
            ch.AddressInPattern++;
        }
    } while (true);
}

void FXM2VTM::ClearPat()
{
    _vtm->Patterns[_pat] = std::make_unique<Pattern>();
    _vtm->Patterns[_pat]->Length = _patSz;
}

} // namespace vt
