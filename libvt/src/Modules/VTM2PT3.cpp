// libvt: module -> Pro Tracker 3 binary export (port of LibVT/Modules/VTM2PT3.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/VTM2PT3.h"

#include "Modules/ModuleData.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"

#include <algorithm>
#include <cstdlib>

namespace vt {

using namespace moduledata;

namespace {

const char* const Pt3Id[2] = {"ProTracker 3.6 compilation of ", "Vortex Tracker II 1.0 module: "};
const char* const ById = " by ";
// C#: "\xB1\x40\xD0\x00"
const std::u16string EmptyPatternString = {u'\xB1', u'\x40', u'\xD0', u'\0'};

// (char)value: C# truncates an int to 16 bits.
inline char16_t C(int value)
{
    return static_cast<char16_t>(value);
}

// Helpers.CopyStringToByteArray(source, destination, destIndex, length):
// (byte)source[i] for min(source.Length, length, destination.Length - destIndex) chars.
template <size_t N>
void CopyStringToByteArray(const std::u16string& source, std::array<uint8_t, N>& destination, int destIndex,
                           int length)
{
    const int copyLength = std::min(std::min(static_cast<int>(source.size()), length), static_cast<int>(N) - destIndex);
    for (int i = 0; i < copyLength; i++)
        destination[destIndex + i] = static_cast<uint8_t>(source[i]);
}

// Helpers.FillChar(array, fillOffset, fillCount, value)
template <size_t N>
void FillChar(std::array<uint8_t, N>& array, int fillOffset, int fillCount, uint8_t fillValue)
{
    for (int i = fillOffset; i < fillOffset + fillCount && i < static_cast<int>(N); i++)
        array[i] = fillValue;
}

} // namespace

bool VTM2PT3::Initialize(std::vector<uint8_t>& data, const PT3& pt3, const VTM& vtm, int& moduleSize)
{
    if (data.size() < 65536)
        data.resize(65536);

    _pt3 = PT3::FromBytes(data);
    _vtm = &vtm;
    moduleSize = 0;

    bool result = false;
    int i, i1, j, k, d;

    // Move(Pt3Id[_vtm.VortexModule_Header and (_vtm.FeaturesLevel = 1), 0], PT3.PT3_Name, 30);
    const std::u16string selectedId =
        AsciiToU16(Pt3Id[vtm.HasHeader && vtm.FeaturesLevel == vt::FeaturesLevel::VTII_PT36 ? 1 : 0]);
    CopyStringToByteArray(selectedId, _pt3.Name, 0, std::min(30, static_cast<int>(selectedId.size())));

    if (vtm.FeaturesLevel != vt::FeaturesLevel::VTII_PT36)
        _pt3.Name[13] = static_cast<uint8_t>(0x35 + static_cast<int>(vtm.FeaturesLevel));

    const std::u16string title = FromUtf8(vtm.Title);
    i = 32;

    if (i > static_cast<int>(title.size()))
        i = static_cast<int>(title.size());

    // Move(_vtm.Title[1], PT3.PT3_Name[30], i);
    CopyStringToByteArray(title, _pt3.Name, 30, i);

    j = 32 - i;

    if (j != 0)
        FillChar(_pt3.Name, 30 + i, j, 32);

    // Move(ById, PT3.PT3_Name[62], 4);
    CopyStringToByteArray(AsciiToU16(ById), _pt3.Name, 62, 4);

    const std::u16string author = FromUtf8(vtm.Author);
    i = 32;

    if (i > static_cast<int>(author.size()))
        i = static_cast<int>(author.size());

    // Move(_vtm.Author[1], PT3.PT3_Name[66], i);
    CopyStringToByteArray(author, _pt3.Name, 66, i);
    FillChar(_pt3.Name, 66 + i, 32 - i + 1, 32);

    _pt3.Table = static_cast<uint8_t>(vtm.NoteTable);
    _pt3.Delay = vtm.InitialDelay;
    _pt3.NumberOfPositions = static_cast<uint8_t>(vtm.Positions.Length);
    _pt3.LoopPosition = static_cast<uint8_t>(vtm.Positions.Loop);
    _pt3.PatternsPointer = static_cast<uint16_t>(0xC9 + _pt3.NumberOfPositions + 1);

    _pt3.SamplePointers.fill(0);
    _pt3.OrnamentPointers.fill(0);

    SetByte(data, 0xC9 + _pt3.NumberOfPositions, 255);

    for (i = 0; i <= MaxPatternIndex; i++) {
        _patterns[i] = false;
        _compiledPatterns[i] = false;
    }

    _maxPattern = 0;

    for (i = 0; i < _pt3.NumberOfPositions; i++) {
        if (_maxPattern < vtm.Positions.Value[i])
            _maxPattern = vtm.Positions.Value[i];

        _patterns.at(vtm.Positions.Value[i]) = true;
        _vtmPat2PT3Pat.at(vtm.Positions.Value[i]) = vtm.Positions.Value[i];
    }

    for (i = 0; i <= _maxPattern; i++) {
        if (_patterns[i])
            continue;

        for (j = i + 1; j <= _maxPattern; j++)
            _vtmPat2PT3Pat[j]--;
    }

    for (i = 0; i < _pt3.NumberOfPositions; i++)
        SetByte(data, 0xC9 + i, static_cast<uint8_t>(_vtmPat2PT3Pat[vtm.Positions.Value[i]] * 3));

    for (i = 0; i < 16; i++)
        _isOrnament[i] = false;

    for (i = 1; i < 32; i++)
        _isSample[i] = false;

    _strNum = 0;

    _alCo[0].Note = 0;
    _alCo[1].Note = 0;
    _alCo[2].Note = 0;
    // BUG in AlCo's pt3 player
    _alCo[0].DeltT = 0;
    _alCo[1].DeltT = 0;
    _alCo[2].DeltT = 0;
    // this all for more compatability with old ZX players
    _alCo[0].TnDl = 0;
    _alCo[1].TnDl = 0;
    _alCo[2].TnDl = 0;

    // BUG in AlCo's pt3 player
    for (i1 = 0; i1 < _pt3.NumberOfPositions; i1++) {
        i = vtm.Positions.Value[i1];

        _patNum = _vtmPat2PT3Pat[i];

        if (!_compiledPatterns[i]) {
            _compiledPatterns[i] = true;

            if (vtm.Patterns[i] != nullptr) {
                const Pattern& pat = *vtm.Patterns[i];
                _prevNoise = 0;

                for (k = 0; k < 3; k++) {
                    AlCo& alco = _alCo[k];
                    std::u16string& ps = _patStrs.at(_strNum);

                    _dl = alco.DeltT;
                    alco.Sample = -1;
                    alco.Ornament = -1;
                    alco.Envelope = -1;
                    alco.Volume = -1;
                    alco.SkipPrev = 255;
                    ps.clear();

                    j = 0;

                    while (j < pat.Length) {
                        const Line& lj = pat.Lines.at(j);
                        const ChannelLine& cj = lj.Channel[k];

                        // new standard in pt3.69
                        _orn = ((cj.Envelope != 0) || (cj.Ornament != 0)) &&
                               ((cj.Ornament != alco.Ornament) || ((alco.Ornament != 0) && (cj.Note == -1)));

                        if (_orn)
                            _isOrnament.at(cj.Ornament) = true;

                        _sam = (cj.Note != -1) && (cj.Sample != 0) && (cj.Sample != alco.Sample);

                        if (_sam) {
                            _isSample.at(cj.Sample) = true;
                            alco.Sample = cj.Sample;
                        }

                        _orn1 = _orn;
                        _sam1 = _sam;

                        if (_sam && _orn && (cj.Envelope != 0)) {
                            // new standard in pt3.69
                            if (cj.Envelope == 15) {
                                if (alco.Envelope != 0) {
                                    _sam1 = false;
                                    _orn1 = false;

                                    ps += C(0xF0 + cj.Ornament);
                                    ps += C(cj.Sample * 2);
                                }
                            } else {
                                _sam1 = false;
                                _orn1 = false;

                                ps += C(0x10 + cj.Envelope);
                                ps += C(lj.Envelope >> 8);
                                ps += C(lj.Envelope);
                                ps += C(cj.Sample * 2);
                                ps += C(0x40 + cj.Ornament);
                            }
                        }

                        if (_sam1)
                            ps += C(0xD0 + cj.Sample);

                        if (_orn1) {
                            ps += C(0x40 + cj.Ornament);

                            if (cj.Envelope >= 1 && cj.Envelope <= 14) {
                                ps += C(0xB1 + cj.Envelope);
                                ps += C(lj.Envelope >> 8);
                                ps += C(lj.Envelope);
                            } else if ((cj.Envelope == 15) && alco.Envelope != 0) {
                                ps += u'\xB0';
                            }
                        }

                        if (!_orn && (cj.Envelope > 0)) {
                            if (cj.Envelope != 15) {
                                ps += C(0xB1 + cj.Envelope);
                                ps += C(lj.Envelope >> 8);
                                ps += C(lj.Envelope);
                            } else if (alco.Envelope != 0) {
                                ps += u'\xB0';
                            }
                        }

                        if (_orn)
                            alco.Ornament = cj.Ornament;

                        if (cj.Envelope != 0)
                            alco.Envelope = (cj.Envelope < 15 ? 1 : 0);

                        if (cj.Volume != 0) {
                            if (cj.Volume != alco.Volume) {
                                ps += C(0xC0 + cj.Volume);
                                alco.Volume = cj.Volume;
                            }
                        }

                        if ((k == 1) && (lj.Noise != _prevNoise)) {
                            _prevNoise = lj.Noise;
                            ps += C(0x20 + lj.Noise);
                        }

                        switch (cj.AdditionalCommand.Number) {
                        case 1:
                        case 2:
                            ps += u'\x01';
                            alco.TnDl = cj.AdditionalCommand.Delay;
                            alco.TnCurDl = alco.TnDl;
                            if (cj.AdditionalCommand.Number == 1)
                                alco.TnStp = cj.AdditionalCommand.Parameter;
                            else
                                alco.TnStp = -cj.AdditionalCommand.Parameter;
                            break;
                        case 3:
                            if ((cj.Note >= 0) ||
                                ((cj.Note != -2) && (vtm.FeaturesLevel >= vt::FeaturesLevel::VTII_PT36))) {
                                ps += u'\x02';
                                alco.TnDl = -cj.AdditionalCommand.Delay;
                                alco.TnCurDl = -alco.TnDl;
                                _dl = alco.DeltT;

                                if (cj.Note >= 0)
                                    _dl += VTModule::GetNoteFreq(vtm.NoteTable, cj.Note) -
                                           VTModule::GetNoteFreq(vtm.NoteTable, alco.Note);

                                if (_dl >= 0)
                                    alco.TnStp = cj.AdditionalCommand.Parameter;
                                else
                                    alco.TnStp = -cj.AdditionalCommand.Parameter;

                                alco.DeltT = _dl;
                            }
                            break;
                        case 4:
                        case 5:
                        case 6:
                            ps += C(cj.AdditionalCommand.Number - 1);
                            break;
                        case 9:
                        case 10:
                            ps += u'\x08';
                            break;
                        case 11:
                            if (cj.AdditionalCommand.Parameter != 0)
                                ps += u'\x09';
                            break;
                        default:
                            break;
                        }

                        if ((cj.Note == -2) ||
                            ((cj.Note >= 0) &&
                             !(cj.AdditionalCommand.Number >= 1 && cj.AdditionalCommand.Number <= 3))) {
                            _dl = 0;
                            alco.TnDl = 0;
                            alco.DeltT = 0;
                        }

                        alco.Skip = 0;
                        d = j;

                        do {
                            if (alco.TnDl != 0) {
                                alco.TnCurDl--;

                                if (alco.TnCurDl == 0) {
                                    alco.TnCurDl = std::abs(alco.TnDl);
                                    alco.DeltT -= alco.TnStp;

                                    if (alco.TnDl < 0) {
                                        if (((alco.DeltT >= 0) && (alco.TnStp < 0)) ||
                                            ((alco.DeltT <= 0) && (alco.TnStp >= 0))) {
                                            alco.TnDl = 0;
                                            alco.DeltT = 0;
                                        }
                                    }
                                }
                            }

                            alco.Skip++;
                            j++;

                            // new standard in pt3.69
                        } while ((j < pat.Length) &&
                                 (pat.Lines.at(j).Channel[k].Note == -1) &&
                                 !(pat.Lines.at(j).Channel[k].AdditionalCommand.Number == 11 &&
                                   pat.Lines.at(j).Channel[k].AdditionalCommand.Parameter != 0) &&
                                 (pat.Lines.at(j).Channel[k].AdditionalCommand.Number == 0 ||
                                  pat.Lines.at(j).Channel[k].AdditionalCommand.Number == 11) &&
                                 (pat.Lines.at(j).Channel[k].Volume == 0) &&
                                 (pat.Lines.at(j).Channel[k].Envelope < 1 ||
                                  pat.Lines.at(j).Channel[k].Envelope > 14) &&
                                 !(pat.Lines.at(j).Channel[k].Envelope == 15 &&
                                   (alco.Envelope != 0 ||
                                    (pat.Lines.at(j).Channel[k].Ornament == 0 && alco.Ornament != 0))) &&
                                 (pat.Lines.at(j).Channel[k].Ornament == 0) &&
                                 ((k != 1) || (pat.Lines.at(d).Noise == pat.Lines.at(j).Noise)));

                        if (alco.Skip != alco.SkipPrev) {
                            ps += u'\xB1';
                            ps += C(alco.Skip);
                            alco.SkipPrev = alco.Skip;
                        }

                        const ChannelLine& cd = pat.Lines.at(d).Channel[k];
                        const AdditionalCommand& cmd = cd.AdditionalCommand;

                        if (cd.Note == -2) {
                            ps += u'\xC0';
                        } else if (cd.Note == -1) {
                            ps += u'\xD0';
                        } else {
                            alco.Note = cd.Note;
                            ps += C(0x50 + alco.Note);
                        }
                        switch (cmd.Number) {
                        case 1:
                            ps += C(cmd.Delay);
                            ps += C(cmd.Parameter);
                            ps += u'\0';
                            break;
                        case 2:
                            ps += C(cmd.Delay);
                            ps += C(-cmd.Parameter);
                            ps += u'\xFF';
                            break;
                        case 3:
                            if ((cd.Note >= 0) ||
                                ((cd.Note != -2) && (vtm.FeaturesLevel >= vt::FeaturesLevel::VTII_PT36))) {
                                if (_dl >= 0) {
                                    ps += C(cmd.Delay);
                                    ps += C(_dl);
                                    ps += C(_dl >> 8);
                                    ps += C(cmd.Parameter);
                                    ps += u'\0';
                                } else {
                                    ps += C(cmd.Delay);
                                    ps += C(-_dl);
                                    ps += C(-_dl >> 8);
                                    ps += C(-cmd.Parameter);
                                    ps += u'\xFF';
                                }
                            }
                            break;
                        case 4:
                        case 5:
                            ps += C(cmd.Parameter);
                            break;
                        case 6:
                            ps += C(cmd.Parameter >> 4);
                            ps += C(cmd.Parameter & 15);
                            break;
                        case 9:
                            ps += C(cmd.Delay);
                            ps += C(cmd.Parameter);
                            ps += u'\0';
                            break;
                        case 10:
                            ps += C(cmd.Delay);
                            ps += C(-cmd.Parameter);
                            ps += u'\xFF';
                            break;
                        case 11:
                            if (cmd.Parameter != 0)
                                ps += C(cmd.Parameter);
                            break;
                        default:
                            break;
                        }

                        _dl = alco.DeltT;
                    }

                    ps += u'\0';
                    _patsIndexes.at(_patNum)[k] = _strNum;

                    for (d = 0; d < _strNum; d++) {
                        if (_patStrs[d] == ps) {
                            _patsIndexes.at(_patNum)[k] = d;
                            _strNum--;
                            break;
                        }
                    }
                    _strNum++;
                }
            } else {
                _patStrs.at(_strNum) = EmptyPatternString;
                _patsIndexes.at(_patNum)[0] = _strNum;
                _patsIndexes.at(_patNum)[1] = _strNum;
                _patsIndexes.at(_patNum)[2] = _strNum;

                for (d = 0; d < _strNum; d++) {
                    if (_patStrs[d] == EmptyPatternString) {
                        _patsIndexes.at(_patNum)[0] = d;
                        _patsIndexes.at(_patNum)[1] = d;
                        _patsIndexes.at(_patNum)[2] = d;

                        _strNum--;
                        break;
                    }
                }

                _strNum++;
            }
        }
    }

    _patNum = _pt3.PatternsPointer + 6 * (_vtmPat2PT3Pat.at(_maxPattern) + 1);

    for (i = 0; i < _strNum; i++) {
        if (_patNum > 65536 - 3 - static_cast<int>(_patStrs[i].size()))
            return result;

        _patOfs.at(i) = _patNum;

        // Move(PatStrs[i][1], PT3.Index[PatNum], Length(PatStrs[i]));
        for (size_t c = 0; c < _patStrs[i].size() && _patNum + static_cast<int>(c) < static_cast<int>(data.size()); c++)
            data[_patNum + c] = static_cast<uint8_t>(_patStrs[i][c]);
        _patNum += static_cast<int>(_patStrs[i].size());
    }

    j = _pt3.PatternsPointer;

    for (i = 0; i <= _maxPattern; i++) {
        if (_patterns[i]) {
            for (k = 0; k < 3; k++) {
                // WordPtr(@PT3.Index[j]) ^ := PatOfs[PatsIndexes[VTMat2PT3Pat[i], k]];
                const uint16_t value = static_cast<uint16_t>(_patOfs.at(_patsIndexes.at(_vtmPat2PT3Pat[i])[k]));
                SetByte(data, j, static_cast<uint8_t>(value));
                SetByte(data, j + 1, static_cast<uint8_t>(value >> 8));

                j += 2;
            }
        }
    }
    for (i = 1; i < 32; i++) {
        if (_isSample[i]) {
            if (_patNum >= 65536 - 2 - 3)
                return result;

            _pt3.SamplePointers[i] = static_cast<uint16_t>(_patNum);

            const Sample* sam = vtm.Samples[i].get();

            if (sam != nullptr)
                SetByte(data, _patNum, sam->Loop);
            else
                SetByte(data, _patNum, 0);

            _patNum++;

            if (sam != nullptr)
                SetByte(data, _patNum, sam->Length);
            else
                SetByte(data, _patNum, 1);

            _patNum++;

            if (_patNum > 65536 - Byte(data, _patNum - 1) * 4 - 3)
                return result;

            if (sam != nullptr) {
                for (j = 0; j < sam->Length; j++) {
                    const SampleTick& t = sam->Ticks.at(j);
                    d = 0;

                    if (!t.Envelope_Enabled)
                        d = 1;

                    d += (t.Add_to_Envelope_or_Noise & 31) << 1;

                    if (t.Amplitude_Sliding) {
                        d |= 0x80;

                        if (t.Amplitude_Slide_Up)
                            d |= 0x40;
                    }

                    SetByte(data, _patNum, static_cast<uint8_t>(d));

                    _patNum++;

                    d = t.Amplitude;

                    if (!t.Mixer_Ton)
                        d |= 0x10;

                    if (!t.Mixer_Noise)
                        d |= 0x80;

                    if (t.Envelope_or_Noise_Accumulation)
                        d |= 0x20;

                    if (t.Ton_Accumulation)
                        d |= 0x40;

                    SetByte(data, _patNum, static_cast<uint8_t>(d));

                    _patNum++;

                    // WordPtr(@PT3.Index[PatNum])^ := _vtm.Samples[i].Items[j].Add_to_Ton;
                    SetWord(data, _patNum, static_cast<uint16_t>(t.AddToTone));

                    _patNum += 2;
                }
            } else {
                // DWordPtr(@PT3.Index[PatNum])^ := $9001;
                SetByte(data, _patNum, 0x01);
                SetByte(data, _patNum + 1, 0x90);
                SetByte(data, _patNum + 2, 0x00);
                SetByte(data, _patNum + 3, 0x00);

                _patNum += 4;
            }
        }
    }

    if (_patNum > 65536 - 3)
        return result;

    _pt3.OrnamentPointers[0] = static_cast<uint16_t>(_patNum);
    SetByte(data, _patNum++, 0);
    SetByte(data, _patNum++, 1);
    SetByte(data, _patNum++, 0);

    for (i = 1; i < 16; i++) {
        if (_isOrnament[i]) {
            if (_patNum >= 65536 - 2)
                return result;

            _pt3.OrnamentPointers[i] = static_cast<uint16_t>(_patNum);

            const Ornament* orn = vtm.Ornaments[i].get();

            if (orn != nullptr)
                SetByte(data, _patNum, static_cast<uint8_t>(orn->Loop));
            else
                SetByte(data, _patNum, 0);

            _patNum++;

            if (orn != nullptr)
                SetByte(data, _patNum, static_cast<uint8_t>(orn->Length));
            else
                SetByte(data, _patNum, 1);

            _patNum++;

            if (_patNum > 65536 - Byte(data, _patNum - 1))
                return result;

            if (orn != nullptr) {
                for (j = 0; j < orn->Length; j++) {
                    SetByte(data, _patNum, static_cast<uint8_t>(orn->Offsets.at(j)));
                    _patNum++;
                }
            } else {
                SetByte(data, _patNum, 0);
                _patNum++;
            }
        }
    }

    // Write the PT3 header back into data[0..sizeof(PT3)-1]
    _pt3.ToBytes(data);

    moduleSize = _patNum;

    result = true;

    return result;
}

} // namespace vt
