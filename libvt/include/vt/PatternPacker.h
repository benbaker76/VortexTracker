// libvt: pattern packer (port of LibVT/PatternPacker.cs).
//
// Ported as written. Note that the C# never allocated ResPattern, so
// CantPack()/Process() threw NullReferenceException as soon as a pattern and
// a line range were set; this port throws std::runtime_error at the same
// point. Arrays are indexed with .at() where the C# could run past the end
// (e.g. DestBlocks[DestBlocks.Length]), so those throw std::out_of_range as
// IndexOutOfRangeException did. C# Line/ChannelLine were references; copies
// between Pattern and ResPattern are value copies here.
#pragma once

#include "vt/Pattern.h"

#include <memory>
#include <vector>

namespace vt {

struct PatternBlock {
    int StartLine = 0;
    int EndLine = 0;
    int Speed = 0;
    int BaseSpeed = 0;
    int Step = 0;
};

class PatternsPacker {
public:
    int FromLine = 0;
    int ToLine = 0;
    vt::Pattern* Pattern = nullptr;  // not owned

    PatternsPacker();

    bool CantPack();
    void Process();

private:
    std::unique_ptr<vt::Pattern> ResPattern;  // never allocated, as in C#
    ChannelLine* Chan0 = nullptr;
    ChannelLine* Chan1 = nullptr;
    ChannelLine* Chan2 = nullptr;
    bool Validated = false;
    bool EntirePattern = false;
    int CurrentBlockNum = 0;
    std::vector<PatternBlock> SrcBlocks;
    std::vector<PatternBlock> DestBlocks;
    PatternBlock SrcBlock;
    PatternBlock DestBlock;
    int RestLines = 0;

    vt::Pattern& Res();
    bool IsEmptyChan(const ChannelLine& chan) const;
    bool IsEmptyLine(int lineIndex);
    bool LineHasSpeedCommand(int lineIndex);
    bool EmptyLinesEnough();
    void PrepareResultPattern();
    void Init();
    void FindBlocks();
    int GetBlockSpeed(int blockIndex);
    int GetBaseSpeed(int blockIndex);
    void CalculateBlockSpeed(int blockIndex);
    void UpdateSpeedCommands(int lineIndex);
    void PackBlock();
    void SetSpeedCommand(int lineIndex, int speed, bool startSpeed);
    int GetSpeedParam(int lineIndex);
    void RemoveSpeedCommand(int lineIndex);
    void SpeedCommandsCleaner();
    void PackBlocks();
};

} // namespace vt
