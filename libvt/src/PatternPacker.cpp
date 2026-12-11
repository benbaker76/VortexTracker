// libvt: port of LibVT/PatternPacker.cs (see the header for its state).

#include "vt/PatternPacker.h"

#include "vt/AY.h"
#include "vt/AppEvents.h"
#include "vt/VTModule.h"

#include <stdexcept>

namespace vt {

PatternsPacker::PatternsPacker()
{
    Validated = false;
    Pattern = nullptr;
    FromLine = -1;
    ToLine = -1;
}

vt::Pattern& PatternsPacker::Res()
{
    if (!ResPattern)
        throw std::runtime_error("Object reference not set to an instance of an object.");
    return *ResPattern;
}

bool PatternsPacker::CantPack()
{
    bool result = false;

    // Can pack
    if (Pattern == nullptr)
        return result;
    if (FromLine == -1)
        return result;
    if (ToLine == -1)
        return result;

    Init();

    result = !EmptyLinesEnough();

    if (!result)
        Validated = true;

    return result;
}

void PatternsPacker::Process()
{
    if (!Validated)
        return;

    PrepareResultPattern();
    FindBlocks();
    PackBlocks();

    // Copy the new pattern to the destination
    Pattern->Length = Res().Length;
    Pattern->Lines = Res().Lines;
    ToLine = DestBlocks.at(DestBlocks.size()).EndLine;

    Init();

    if (!EmptyLinesEnough())
        return;

    FindBlocks();
    PackBlocks();

    Pattern->Length = Res().Length;
    Pattern->Lines = Res().Lines;
}

bool PatternsPacker::IsEmptyChan(const ChannelLine& chan) const
{
    return chan.Note == -1 && chan.Sample == 0 && chan.Ornament == 0 && chan.Volume == 0 && chan.Envelope == 0 &&
           chan.AdditionalCommand.Number == 0 && chan.AdditionalCommand.Delay == 0 && chan.AdditionalCommand.Parameter == 0;
}

bool PatternsPacker::IsEmptyLine(int lineIndex)
{
    Line& line = Pattern->Lines.at(lineIndex);
    Chan0 = &line.Channel[0];
    Chan1 = &line.Channel[1];
    Chan2 = &line.Channel[2];

    return IsEmptyChan(*Chan0) && IsEmptyChan(*Chan1) && IsEmptyChan(*Chan2) && line.Noise == 0 && line.Envelope == 0;
}

bool PatternsPacker::LineHasSpeedCommand(int lineIndex)
{
    const Line& line = Res().Lines.at(lineIndex);
    return line.Channel[0].AdditionalCommand.Number == 0xB || line.Channel[1].AdditionalCommand.Number == 0xB ||
           line.Channel[2].AdditionalCommand.Number == 0xB;
}

bool PatternsPacker::EmptyLinesEnough()
{
    int counter = 0;

    for (int i = FromLine; i <= ToLine; i++) {
        if (IsEmptyLine(i))
            counter++;

        if (counter == 1)
            return true;
    }

    return false;
}

void PatternsPacker::PrepareResultPattern()
{
    // The C# returned at once; the rest of its body was unreachable.
}

void PatternsPacker::Init()
{
    RestLines = 0;
    SrcBlocks.clear();
    DestBlocks.clear();

    for (int i = 0; i < MaxPatternLength; i++) {
        Res().Lines[i].Channel[0] = ChannelLine();
        Res().Lines[i].Channel[1] = ChannelLine();
        Res().Lines[i].Channel[2] = ChannelLine();
    }

    EntirePattern = FromLine == 0 && ToLine == Pattern->Length - 1;

    // Set FromLine to a non-empty line
    if (IsEmptyLine(FromLine)) {
        for (int i = FromLine; i <= Pattern->Length - 1; i++) {
            if (!IsEmptyLine(i)) {
                FromLine = i;
                break;
            }
        }
    }

    if (IsEmptyLine(ToLine)) {
        for (int i = ToLine; i >= FromLine; i--) {
            if (!IsEmptyLine(i)) {
                RestLines = ToLine - i;
                ToLine = i;
                break;
            }
        }
    }
}

void PatternsPacker::FindBlocks()
{
    int emptyLineCounter = 0;
    int lineIndex = FromLine;
    int blockIndex = 0;

    while (lineIndex <= ToLine) {
        const bool lineIsEmpty = IsEmptyLine(lineIndex);

        if (lineIsEmpty) {
            lineIndex++;
            emptyLineCounter++;
            continue;
        }

        // Line is not empty: start a new block
        if (emptyLineCounter == 0) {
            // Finalize the previous block, if any
            if (lineIndex > FromLine) {
                SrcBlocks.at(blockIndex).EndLine = lineIndex - 1;
                DestBlocks.at(blockIndex).EndLine = lineIndex - 1;
            }

            // Create a new block (the C# reallocated, dropping the old ones)
            blockIndex = static_cast<int>(SrcBlocks.size());
            SrcBlocks = std::vector<PatternBlock>(blockIndex + 1);
            SrcBlocks[blockIndex].StartLine = lineIndex;
            SrcBlocks[blockIndex].EndLine = -1;
            DestBlocks = std::vector<PatternBlock>(blockIndex + 1);
            DestBlocks[blockIndex].StartLine = lineIndex;
            DestBlocks[blockIndex].EndLine = -1;
            lineIndex++;
            continue;
        }

        if (emptyLineCounter > 0)
            emptyLineCounter = 0;

        lineIndex++;
    }

    // Finalize the last block
    if (SrcBlocks.at(blockIndex).EndLine == -1) {
        SrcBlocks[blockIndex].EndLine = lineIndex - 1;
        DestBlocks.at(blockIndex).EndLine = lineIndex - 1;
    }

    // Check for skipped lines
    blockIndex = 0;
    for (;;) {
        const PatternBlock srcBlock = SrcBlocks.at(blockIndex);

        CalculateBlockSpeed(blockIndex);

        lineIndex = srcBlock.StartLine;

        do {
            if (lineIndex == srcBlock.StartLine) {
                lineIndex += srcBlock.Step;
                continue;
            }

            // Line skipped: insert a new block
            if (!IsEmptyLine(lineIndex - 1)) {
                SrcBlocks = std::vector<PatternBlock>(SrcBlocks.size() + 1);
                DestBlocks = std::vector<PatternBlock>(DestBlocks.size() + 1);

                // Shift blocks
                for (int i = static_cast<int>(SrcBlocks.size()); i >= blockIndex + 1; i--) {
                    SrcBlocks.at(i) = SrcBlocks.at(i - 1);
                    DestBlocks.at(i) = DestBlocks.at(i - 1);
                }

                SrcBlocks.at(blockIndex + 1).StartLine = lineIndex - 1;
                DestBlocks.at(blockIndex + 1).StartLine = lineIndex - 1;

                SrcBlocks.at(blockIndex).EndLine = lineIndex - 2;
                DestBlocks.at(blockIndex).EndLine = lineIndex - 2;
                break;
            }

            lineIndex += srcBlock.Step;
        } while (lineIndex < srcBlock.EndLine);

        blockIndex++;

        if (blockIndex > static_cast<int>(SrcBlocks.size()))
            break;
    }

    // Empty lines at the pattern bottom: add a new block
    if (RestLines > 0) {
        SrcBlocks = std::vector<PatternBlock>(SrcBlocks.size() + 1);
        DestBlocks = std::vector<PatternBlock>(DestBlocks.size() + 1);
        SrcBlocks.at(blockIndex).StartLine = SrcBlocks.at(blockIndex - 1).EndLine + 1;
        SrcBlocks.at(blockIndex).EndLine = SrcBlocks.at(blockIndex).StartLine + RestLines - 1;
        DestBlocks.at(blockIndex).StartLine = SrcBlocks.at(blockIndex).StartLine;
        DestBlocks.at(blockIndex).EndLine = SrcBlocks.at(blockIndex).EndLine;

        CalculateBlockSpeed(blockIndex);
    }
}

int PatternsPacker::GetBlockSpeed(int blockIndex)
{
    PatternBlock srcBlock = SrcBlocks.at(blockIndex);  // a copy, as the C# struct was

    if (srcBlock.EndLine - srcBlock.StartLine <= 1) {
        srcBlock.Step = srcBlock.EndLine - srcBlock.StartLine;
        return srcBlock.BaseSpeed;
    }

    int notEmptyLineNum = -1;
    srcBlock.Step = srcBlock.EndLine - srcBlock.StartLine;

    // Find the minimal distance between lines
    for (int i = srcBlock.StartLine; i <= srcBlock.EndLine; i++) {
        if (IsEmptyLine(i))
            continue;

        if (notEmptyLineNum == -1) {
            notEmptyLineNum = i;
            continue;
        }

        const int distance = i - notEmptyLineNum;
        if (distance < srcBlock.Step)
            srcBlock.Step = distance;

        notEmptyLineNum = i;
    }

    return srcBlock.Step * srcBlock.BaseSpeed;
}

int PatternsPacker::GetBaseSpeed(int blockIndex)
{
    AY::ChipCount = 1;

    // Detect speed
    AppEvents::SendEvent(EventType::RerollToLineNum, 0, SrcBlocks.at(blockIndex).StartLine, true);
    return VTModule::PlayArgs[VTModule::ChipIndex].Delay;
}

void PatternsPacker::CalculateBlockSpeed(int blockIndex)
{
    // Copies, as the C# structs were: SrcBlocks/DestBlocks are not changed.
    PatternBlock srcBlock = SrcBlocks.at(blockIndex);
    [[maybe_unused]] PatternBlock destBlock = DestBlocks.at(blockIndex);
    srcBlock.BaseSpeed = GetBaseSpeed(blockIndex);
    srcBlock.Speed = GetBlockSpeed(blockIndex);
    destBlock.Speed = srcBlock.Speed;
    destBlock.BaseSpeed = srcBlock.BaseSpeed;
    destBlock.Step = srcBlock.Step;
}

void PatternsPacker::UpdateSpeedCommands(int lineIndex)
{
    Line& line = Res().Lines.at(lineIndex);
    Chan0 = &line.Channel[0];
    Chan1 = &line.Channel[1];
    Chan2 = &line.Channel[2];

    if (lineIndex == DestBlock.EndLine &&
        (Chan0->AdditionalCommand.Number == 0xB || Chan1->AdditionalCommand.Number == 0xB || Chan2->AdditionalCommand.Number == 0xB))
        return;

    if (Chan0->AdditionalCommand.Number == 0xB)
        Chan0->AdditionalCommand.Parameter = static_cast<uint8_t>(Chan0->AdditionalCommand.Parameter + static_cast<uint8_t>(DestBlock.Speed));
    else if (Chan1->AdditionalCommand.Number == 0xB)
        Chan1->AdditionalCommand.Parameter = static_cast<uint8_t>(Chan1->AdditionalCommand.Parameter + static_cast<uint8_t>(DestBlock.Speed));
    else if (Chan2->AdditionalCommand.Number == 0xB)
        Chan2->AdditionalCommand.Parameter = static_cast<uint8_t>(Chan2->AdditionalCommand.Parameter + static_cast<uint8_t>(DestBlock.Speed));
}

void PatternsPacker::PackBlock()
{
    if (CurrentBlockNum > 0)
        DestBlock.StartLine = DestBlocks.at(CurrentBlockNum - 1).EndLine + 1;

    int srcLine = SrcBlock.StartLine;
    const int blockLength = SrcBlock.EndLine - SrcBlock.StartLine;

    DestBlock.EndLine = blockLength == 0 ? DestBlock.StartLine : DestBlock.StartLine + (blockLength / SrcBlock.Step);

    // Just copy the line without compression
    if (DestBlock.StartLine == DestBlock.EndLine) {
        Res().Lines.at(DestBlock.StartLine) = Pattern->Lines.at(srcLine);
        return;
    }

    // Compress
    for (int i = DestBlock.StartLine; i <= DestBlock.EndLine; i++) {
        Res().Lines.at(i) = Pattern->Lines.at(srcLine);

        UpdateSpeedCommands(i);

        if (i < DestBlock.EndLine)
            srcLine += SrcBlock.Step;
    }

    // Set the block start speed
    SetSpeedCommand(DestBlock.StartLine, DestBlock.Speed, true);

    // Restore the base speed after
    SetSpeedCommand(DestBlock.EndLine, DestBlock.BaseSpeed, false);
}

void PatternsPacker::SetSpeedCommand(int lineIndex, int speed, bool startSpeed)
{
    if (!startSpeed && speed == DestBlock.Speed)
        return;

    if (lineIndex == DestBlock.EndLine && LineHasSpeedCommand(lineIndex))
        return;

    Line& line = Res().Lines.at(lineIndex);
    Chan0 = &line.Channel[0];
    Chan1 = &line.Channel[1];
    Chan2 = &line.Channel[2];

    if (startSpeed && LineHasSpeedCommand(lineIndex)) {
        if (Chan0->AdditionalCommand.Number == 0xB)
            Chan0->AdditionalCommand.Parameter = static_cast<uint8_t>(speed);
        else if (Chan1->AdditionalCommand.Number == 0xB)
            Chan1->AdditionalCommand.Parameter = static_cast<uint8_t>(speed);
        else if (Chan2->AdditionalCommand.Number == 0xB)
            Chan2->AdditionalCommand.Parameter = static_cast<uint8_t>(speed);
        return;
    }

    ChannelLine* target = Chan0->AdditionalCommand.Number == 0 ? Chan0
                          : Chan1->AdditionalCommand.Number == 0 ? Chan1
                                                                 : Chan2;
    target->AdditionalCommand.Number = 0xB;
    target->AdditionalCommand.Delay = 0;
    target->AdditionalCommand.Parameter = static_cast<uint8_t>(speed);
}

int PatternsPacker::GetSpeedParam(int lineIndex)
{
    const Line& line = Res().Lines.at(lineIndex);
    if (line.Channel[0].AdditionalCommand.Number == 0xB)
        return line.Channel[0].AdditionalCommand.Parameter;
    if (line.Channel[1].AdditionalCommand.Number == 0xB)
        return line.Channel[1].AdditionalCommand.Parameter;
    if (line.Channel[2].AdditionalCommand.Number == 0xB)
        return line.Channel[2].AdditionalCommand.Parameter;
    return 0;
}

void PatternsPacker::RemoveSpeedCommand(int lineIndex)
{
    Line& line = Res().Lines.at(lineIndex);
    for (int ch = 0; ch < 3; ch++) {
        if (line.Channel[ch].AdditionalCommand.Number == 0xB) {
            line.Channel[ch].AdditionalCommand.Number = 0;
            line.Channel[ch].AdditionalCommand.Parameter = 0;
            return;
        }
    }
}

void PatternsPacker::SpeedCommandsCleaner()
{
    int lastSpeed = -1;

    for (int i = 0; i <= static_cast<int>(Res().Lines.size()); i++) {  // <=: as the C#, which overran
        if (!LineHasSpeedCommand(i))
            continue;

        const int speed = GetSpeedParam(i);

        if (lastSpeed == -1) {
            lastSpeed = speed;
            continue;
        }

        if (speed == lastSpeed)
            RemoveSpeedCommand(i);

        lastSpeed = speed;
    }
}

void PatternsPacker::PackBlocks()
{
    int blockIndex;

    for (blockIndex = 0; blockIndex <= static_cast<int>(SrcBlocks.size()); blockIndex++) {
        CurrentBlockNum = blockIndex;
        SrcBlock = SrcBlocks.at(blockIndex);
        DestBlock = DestBlocks.at(blockIndex);
        PackBlock();
    }

    if (EntirePattern)
        Res().Length = DestBlock.EndLine + 1;
    else {
        for (int i = 0; i < DestBlocks.at(0).StartLine; i++)
            Res().Lines.at(i) = Pattern->Lines.at(i);

        int lineIndex = DestBlocks.at(SrcBlocks.size()).EndLine;

        for (int srcLine = SrcBlocks.at(DestBlocks.size()).EndLine + 1; srcLine <= Pattern->Length - 1; srcLine++) {
            lineIndex++;
            Res().Lines.at(lineIndex) = Pattern->Lines.at(srcLine);
        }

        Res().Length = lineIndex + 1;
    }

    SpeedCommandsCleaner();
}

} // namespace vt
