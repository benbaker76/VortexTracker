// libvt: the ST-Sound digidrum samples (port of LibVT/AY/DigiDrum.cs).
//
// Extracted from ST-Sound (YM files player library) by Arnaud Carre.
// Data only; nothing in LibVT used it.
#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace vt {

class DigiDrum {
public:
    static const std::array<uint8_t, 631> Sample00;
    static const std::array<uint8_t, 631> Sample01;
    static const std::array<uint8_t, 490> Sample02;
    static const std::array<uint8_t, 490> Sample03;
    static const std::array<uint8_t, 699> Sample04;
    static const std::array<uint8_t, 505> Sample05;
    static const std::array<uint8_t, 727> Sample06;
    static const std::array<uint8_t, 480> Sample07;
    static const std::array<uint8_t, 2108> Sample08;
    static const std::array<uint8_t, 4231> Sample09;
    static const std::array<uint8_t, 378> Sample10;
    static const std::array<uint8_t, 1527> Sample11;
    static const std::array<uint8_t, 258> Sample12;
    static const std::array<uint8_t, 258> Sample13;
    static const std::array<uint8_t, 451> Sample14;
    static const std::array<uint8_t, 1795> Sample15;
    static const std::array<uint8_t, 271> Sample16;
    static const std::array<uint8_t, 633> Sample17;
    static const std::array<uint8_t, 1379> Sample18;
    static const std::array<uint8_t, 147> Sample19;
    static const std::array<uint8_t, 139> Sample20;
    static const std::array<uint8_t, 85> Sample21;
    static const std::array<uint8_t, 150> Sample22;
    static const std::array<uint8_t, 507> Sample23;
    static const std::array<uint8_t, 230> Sample24;
    static const std::array<uint8_t, 120> Sample25;
    static const std::array<uint8_t, 271> Sample26;
    static const std::array<uint8_t, 293> Sample27;
    static const std::array<uint8_t, 391> Sample28;
    static const std::array<uint8_t, 391> Sample29;
    static const std::array<uint8_t, 391> Sample30;
    static const std::array<uint8_t, 407> Sample31;
    static const std::array<uint8_t, 407> Sample32;
    static const std::array<uint8_t, 407> Sample33;
    static const std::array<uint8_t, 317> Sample34;
    static const std::array<uint8_t, 407> Sample35;
    static const std::array<uint8_t, 311> Sample36;
    static const std::array<uint8_t, 459> Sample37;
    static const std::array<uint8_t, 329> Sample38;
    static const std::array<uint8_t, 656> Sample39;

    // C# SampleAdress (sic): the 40 samples in order.
    static const std::array<std::span<const uint8_t>, 40> SampleAdress;
    static constexpr std::array<int, 40> SampleLen = {
        631, 631, 490, 490, 699, 505, 727, 480, 2108, 4231,
        378, 1527, 258, 258, 451, 1795, 271, 633, 1379, 147,
        139, 85, 150, 507, 230, 120, 271, 293, 391, 391,
        391, 407, 407, 407, 317, 407, 311, 459, 329, 656,
    };
};

} // namespace vt
