// SPDX-License-Identifier: MIT
#pragma once

#include <array>

namespace model {

struct MusicalKey {
    char letter;
    int column;
    bool upper;
    constexpr int lane() const { return column < 8 ? column + (upper ? 8 : 0) : -1; }
};

inline constexpr std::array<MusicalKey, 19> musical_keys{{
    {'a', 0, false}, {'s', 1, false}, {'d', 2, false}, {'f', 3, false},
    {'g', 4, false}, {'h', 5, false}, {'j', 6, false}, {'k', 7, false},
    {'q', 0, true}, {'w', 1, true}, {'e', 2, true}, {'r', 3, true},
    {'t', 4, true}, {'y', 5, true}, {'u', 6, true}, {'i', 7, true},
    {'l', 8, false}, {'o', 8, true}, {'p', 9, true},
}};

constexpr int musical_key(int letter) {
    for (int i = 0; i < int(musical_keys.size()); ++i)
        if (musical_keys[i].letter == letter) return i;
    return -1;
}

enum class PlayScale {
    Chromatic, Minor, Major, MajorPentatonic, Dorian, Phrygian, Lydian, Mixolydian,
    Locrian, MinorPentatonic, MinorBlues, MajorBlues, HarmonicMinor, MelodicMinor
};
struct ScaleDefinition { const char* name; unsigned degrees; };
template <int... Offsets>
inline constexpr unsigned scale_degrees = ((1u << Offsets) | ...);

inline constexpr ScaleDefinition play_scales[]{
    {"Chromatic",   0xfff},
    {"Minor",       scale_degrees<0, 2, 3, 5, 7, 8, 10>},
    {"Major",       scale_degrees<0, 2, 4, 5, 7, 9, 11>},
    {"Major Pent",  scale_degrees<0, 2, 4, 7, 9>},
    {"Dorian",      scale_degrees<0, 2, 3, 5, 7, 9, 10>},
    {"Phrygian",    scale_degrees<0, 1, 3, 5, 7, 8, 10>},
    {"Lydian",      scale_degrees<0, 2, 4, 6, 7, 9, 11>},
    {"Mixolydian",  scale_degrees<0, 2, 4, 5, 7, 9, 10>},
    {"Locrian",     scale_degrees<0, 1, 3, 5, 6, 8, 10>},
    {"Minor Pent",  scale_degrees<0, 3, 5, 7, 10>},
    {"Minor Blues", scale_degrees<0, 3, 5, 6, 7, 10>},
    {"Major Blues", scale_degrees<0, 2, 3, 4, 7, 9>},
    {"Harm Minor",  scale_degrees<0, 2, 3, 5, 7, 8, 11>},
    {"Mel Minor",   scale_degrees<0, 2, 3, 5, 7, 9, 11>},
};
inline constexpr std::array pitch_names{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

struct KeyboardSettings {
    static constexpr int max_octave = 8;
    int root = 0;
    PlayScale scale = PlayScale::Chromatic;
    int octave = 3;

    constexpr bool valid() const {
        return unsigned(root) < pitch_names.size() && unsigned(scale) < std::size(play_scales) &&
            unsigned(octave) <= max_octave;
    }
    constexpr bool operator==(const KeyboardSettings& other) const {
        return root == other.root && scale == other.scale && octave == other.octave;
    }
};

constexpr bool black_key(int semitone) {
    return scale_degrees<1, 3, 6, 8, 10> & (1u << (semitone % 12));
}

constexpr int chromatic_semitone(MusicalKey key, int root) {
    int natural = root + black_key(root);
    for (int column = 0; column < key.column; ++column) {
        ++natural;
        if (black_key(natural)) ++natural;
    }
    if (!key.upper) return natural;
    // Each sharp aligns with the natural immediately to its right on a
    // piano. A sharp root starts on Q, immediately before A's first natural.
    const int accidental = natural - 1;
    return accidental >= root && black_key(accidental) ? accidental : -1;
}

constexpr int musical_pitch(MusicalKey key, int octave, PlayScale scale, int root) {
    int offset = root;
    if (scale == PlayScale::Chromatic) offset = chromatic_semitone(key, root);
    else {
        const unsigned degrees = play_scales[int(scale)].degrees;
        // The upper row continues immediately after the nine lower keys.
        int degree = 0;
        for (int i = key.column + (key.upper ? 9 : 0); i > 0; --i)
            do { ++degree; } while (!(degrees & (1u << (degree % 12))));
        offset += degree;
    }
    if (offset < 0) return -1;
    const int pitch = 12 * (octave + 1) + offset;
    return pitch >= 0 && pitch <= 127 ? pitch : -1;
}
}
