// See vt/Headless.h. Moved from vtcli, where the golden checks verify the
// export it drives against the C# library's, byte for byte.

#include "vt/Headless.h"

#include "vt/AY.h"
#include "vt/AppEvents.h"
#include "vt/Main.h"
#include "vt/SoundChip.h"
#include "vt/VTModule.h"
#include "vt/WaveAyumi.h"
#include "vt/WaveOutAPI.h"

#include <any>

namespace vt {

void Headless::BeginExport() { WindowPositionIndex = {}; }

bool Headless::Dispatch(AppEventArgs& e)
{
    switch (e.EventType) {
    case EventType::SetFromAndToPosition:
        // ChildForm.SetFromAndToPosition: the whole module for PlayAll;
        // otherwise the range the host put in FromPosition / ToPosition
        // (the C# took the positions selection, or the current position)
        if (WaveAyumi::PlayAll) {
            WaveAyumi::FromPosition = 0;
            WaveAyumi::ToPosition = AY::PlayingModule[0]->Positions.Length - 1;
        }
        WaveAyumi::PositionCount = WaveAyumi::ToPosition - WaveAyumi::FromPosition + 1;
        break;
    case EventType::RestartPlayingPosition:
        RestartPlayingPosition(std::any_cast<int>(e.Params.at(0)));
        break;
    case EventType::ChangePositions:
        ChangePositions(std::any_cast<int>(e.Params.at(0)));
        break;
    default:
        return false;
    }
    e.Complete();
    return true;
}

// ChildForm.RerollToInt
void Headless::RerollToInt(int intIndex, int chip)
{
    VTM* vtm = AY::PlayingModule[chip];
    VTModule::Module_SetPointer(vtm, chip);
    VTModule::Module_SetDelay(static_cast<int8_t>(vtm->InitialDelay));
    VTModule::Module_SetCurrentPosition(0);
    if (intIndex > 0) {
        do {
            if (VTModule::Module_PlayCurrentLine() == PlayLineResult::AllPatternsEnded) {
                if (!AY::LoopAllowed && (!Main::LoopAllAllowed || AY::ChipCount != 1)) {
                    AY::RealEnd[chip] = true;
                    AY::SoundChip[chip]->SetAmplitudeA(0);
                    AY::SoundChip[chip]->SetAmplitudeB(0);
                    AY::SoundChip[chip]->SetAmplitudeC(0);
                }
            }
        } while (VTModule::PlayArgs[chip].IntCount < intIndex && !AY::RealEnd[chip]);
        WaveOutAPI::LineReady = true;
    }
}

// ChildForm.RestartPlayingPosition on the lead window, without UnResetPlaying
void Headless::RestartPlayingPosition(int position)
{
    if (!WaveOutAPI::IsPlaying || AY::PlayMode == PlayModes::PlayLine)
        return;
    VTM* vtm = AY::PlayingModule[0];
    if (position > vtm->Positions.Length - 1)
        return;
    WaveOutAPI::InitForAllTypes(true);
    VTModule::Module_SetPointer(vtm, 0);
    VTModule::Module_SetDelay(static_cast<int8_t>(vtm->InitialDelay));
    VTModule::Module_SetCurrentPosition(0);
    if (position > 0) {
        PlayLineResult r;
        do
            r = VTModule::Module_PlayCurrentLine();
        while (r != PlayLineResult::AllPatternsEnded && VTModule::PlayArgs[0].PositionIndex != position);
        WaveOutAPI::LineReady = true;
    }
    for (int i = 1; i < AY::ChipCount; i++)
        RerollToInt(VTModule::PlayArgs[0].IntCount, i);
}

// ChildForm.ChangePositions, lead window = chip 0
void Headless::ChangePositions(int chip)
{
    VTM* vtm = AY::PlayingModule[chip];
    const int ci = VTModule::ChipIndex;
    if (chip != 0) {
        if (WindowPositionIndex[chip] >= vtm->Positions.Length - 1)
            VTModule::Module_SetCurrentPosition(vtm->Positions.Loop);
        else
            VTModule::Module_SetCurrentPosition(VTModule::PlayArgs[ci].PositionIndex + 1);
        WindowPositionIndex[chip] = VTModule::PlayArgs[ci].PositionIndex;
        return;
    }
    if (VTModule::PlayArgs[ci].PositionIndex == WaveAyumi::ToPosition) {
        if (WaveAyumi::PlayAll)
            VTModule::Module_SetCurrentPosition(vtm->Positions.Loop);
        else
            VTModule::Module_SetCurrentPosition(WaveAyumi::FromPosition);
        if (WaveOutAPI::ExportLoops > 0)
            WaveOutAPI::ExportLoops--;
        else
            WaveOutAPI::ExportFinished = true;
    } else {
        VTModule::Module_SetCurrentPosition(VTModule::PlayArgs[ci].PositionIndex + 1);
    }
    WindowPositionIndex[0] = VTModule::PlayArgs[ci].PositionIndex;
}

} // namespace vt
