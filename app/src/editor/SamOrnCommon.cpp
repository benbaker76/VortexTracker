#include "editor/SamOrnCommon.h"

namespace editor {

SamOrnClipboard& SamOrnClipboard::Get()
{
    static SamOrnClipboard clipboard;
    return clipboard;
}

void SamOrnRequests::Merge(const SamOrnRequests& o)
{
    redraw |= o.redraw;
    modified |= o.modified;
    lengthLoopChanged |= o.lengthLoopChanged;
    indexChanged |= o.indexChanged;
    octaveChanged |= o.octaveChanged;
    focusTestLine |= o.focusTestLine;
    focusEditor |= o.focusEditor;
    if (o.playTestLine >= 0)
        playTestLine = o.playTestLine;
    stopTestLine |= o.stopTestLine;
    if (o.openSample >= 0)
        openSample = o.openSample;
    if (o.openOrnament >= 0)
        openOrnament = o.openOrnament;
    if (!o.message.empty())
        message = o.message;
}

char KeyChar(const KeyEvent& e)
{
    if (e.key != Key::Character || e.text.size() != 1)
        return 0;
    char c = e.text[0];
    if (c >= 'A' && c <= 'Z')
        c = static_cast<char>(c - 'A' + 'a');
    return c;
}

int NoteKey(const KeyEvent& e)
{
    switch (KeyChar(e)) {
    case 'a': return -2;
    case 'k': return -1;
    case 'z': return 0;
    case 's': return 1;
    case 'x': return 2;
    case 'd': return 3;
    case 'c': return 4;
    case 'v': return 5;
    case 'g': return 6;
    case 'b': return 7;
    case 'h': return 8;
    case 'n': return 9;
    case 'j': return 10;
    case 'm': return 11;
    case ',': return 12;
    case 'l': return 13;
    case '.': return 14;
    case ';': return 15;
    case '/': return 16;
    case 'q': return 12;
    case '2': return 13;
    case 'w': return 14;
    case '3': return 15;
    case 'e': return 16;
    case 'r': return 17;
    case '5': return 18;
    case 't': return 19;
    case '6': return 20;
    case 'y': return 21;
    case '7': return 22;
    case 'u': return 23;
    case 'i': return 24;
    case '9': return 25;
    case 'o': return 26;
    case '0': return 27;
    case 'p': return 28;
    case '[': return 29;
    case '=': return 30;
    case ']': return 31;
    default: return -3;
    }
}

int HexKey(const KeyEvent& e)
{
    const char c = KeyChar(e);
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

bool SameTick(const vt::SampleTick& a, const vt::SampleTick& b)
{
    return a.AddToTone == b.AddToTone && a.Ton_Accumulation == b.Ton_Accumulation && a.Amplitude == b.Amplitude &&
           a.Amplitude_Sliding == b.Amplitude_Sliding && a.Amplitude_Slide_Up == b.Amplitude_Slide_Up &&
           a.Envelope_Enabled == b.Envelope_Enabled &&
           a.Envelope_or_Noise_Accumulation == b.Envelope_or_Noise_Accumulation &&
           a.Add_to_Envelope_or_Noise == b.Add_to_Envelope_or_Noise && a.Mixer_Ton == b.Mixer_Ton &&
           a.Mixer_Noise == b.Mixer_Noise;
}

bool SameSample(const vt::Sample& a, const vt::Sample& b)
{
    if (a.Length != b.Length || a.Loop != b.Loop || a.Enabled != b.Enabled)
        return false;
    for (size_t i = 0; i < a.Ticks.size(); i++)
        if (!SameTick(a.Ticks[i], b.Ticks[i]))
            return false;
    return true;
}

int8_t Ns(int n)
{
    return (n & 0x10) == 0 ? static_cast<int8_t>(n & 0xF) : static_cast<int8_t>(n | 0xF0);
}

} // namespace editor
