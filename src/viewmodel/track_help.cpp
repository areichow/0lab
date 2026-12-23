// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

#include <algorithm>
#include <array>

namespace viewmodel {
namespace {
using namespace model;
using app::InputAction;

struct HelpLine {
    const char* key;
    const char* text;
};

struct HelpSection {
    const char* title;
    const char* short_title;
};

struct HelpTopic {
    int section;
    const char* id;
    const char* toc_title;
    const char* title;
    const HelpLine* lines;
    int line_count;
};

enum TopicId : int {
    kCoreRules = 0,
    kCoreTransport,
    kModShiftAlt,
    kModGoScope,
    kModOverlays,
    kSeqPoly,
    kSeqMono,
    kSeqDrum,
    kPatBank,
    kPatChain,
    kAutoScreen,
    kEngJuno,
    kEngDx7,
    kEngDrum,
    kEngLv2,
    kEngMidi,
    kFxSlots,
    kFxMacros,
    kFxRouting,
    kPlayScreen,
    kTracksScreen,
    kMixerScreen,
    kSongScreen,
    kTimeDrawer,
    kFilesScreen,
    kSetupScreen,
    kEngBrowser,
    kPatchManager,
    kLearnManager,
    kMidiMonitor,
    kTopicCount
};

constexpr HelpSection kSections[] = {
    {"CORE RULES", "CORE"},
    {"MODIFIERS", "MODS"},
    {"RIBBON SCREENS", "RIBBON"},
    {"GLOBAL SCREENS", "GLOBAL"},
    {"PHASE 5 TOOLS", "TOOLS"},
};
constexpr int kSectionCount = int(std::size(kSections));

// Section 0: Core Rules
constexpr HelpLine kLinesCoreRules[] = {
    {"", "#SIX CORE RULES"},
    {"F Z X C", "Steer cursor, row, lane or control"},
    {"K B N M", "Adjust focused value (coarse / fine)"},
    {"Tab", "Switch pane, ribbon or focus group"},
    {"<3 / 9>", "Page bars, banks, octaves or screens"},
    {"4..8", "Context action softkeys on bottom bar"},
    {"1 / 2", "Previous / next track anywhere"},
    {"Esc", "Unwind overlay, pane or return screen"},
    {"Fn+H", "Open or close context-sensitive Help"},
    {"", "#SCREEN SHORTCUTS"},
    {"P Q A E R L", "Track ribbon: PAT SEQ AUTO ENG FX PLAY"},
    {"T I S W O U", "Global: TRK MIX SONG TIME FILES SETUP"},
};

constexpr HelpLine kLinesCoreTransport[] = {
    {"", "#TRANSPORT & RECORDING"},
    {"Space", "Start or stop playback transport"},
    {"0 (tap)", "Toggle live DUB overdub recording"},
    {"0 (hold)", "Arm TAKE recording into pattern"},
    {"Ctrl+R", "Start/stop master WAV recording"},
    {"", "#PROJECT & SAFETY"},
    {"Ctrl+S", "Save current .0tr project"},
    {"Ctrl+O", "Open FILES project tab"},
    {"Ctrl+N", "Create new project (confirm if dirty)"},
    {"Ctrl+Z/Y", "Undo / Redo last project change"},
    {"Ctrl+Esc", "PANIC: silence all sound & stop"},
    {"Hold Esc", "Quit 0lab (prompts if unsaved)"},
    {"Fn+A/S/D", "System mute / volume down / up"},
    {"Fn+U/I", "Display brightness down / up"},
    {"Fn+J", "Capture 320x170 PNG screenshot"},
};

// Section 1: Modifiers
constexpr HelpLine kLinesModShiftAlt[] = {
    {"", "#SHIFT LAYER (LIVE KEYB / PADS)"},
    {"Shift+Key", "Play live synth notes or drum pads"},
    {"Shift+1/2", "Step previous / next track"},
    {"Shift+3/9", "Shift live keyboard octave down / up"},
    {"Shift+4/5", "Cycle scale / root note (synth)"},
    {"Shift+6", "Toggle chord stack mode"},
    {"Shift+7/8", "Step record / cycle note velocity"},
    {"", "#ALT LAYER (PERFORMANCE)"},
    {"Alt (hold)", "Momentary mute/solo or drum pad mute"},
    {"Alt (tap)", "One-shot Alt layer; double-tap locks"},
    {"Alt+4..8", "Toggle track mutes or pattern queue"},
    {"Alt+K/B/N/M", "Live macro or quick performance tweak"},
    {"Esc", "Release Shift / Alt performance lock"},
};

constexpr HelpLine kLinesModGoScope[] = {
    {"", "#GO LEADER [G]"},
    {"G + 1..9", "Jump to track or pattern by number"},
    {"G + 4..8", "Jump to ribbon or global screen"},
    {"G + 3/9", "Toggle ribbon vs global GO targets"},
    {"G + G", "Return to previous screen"},
    {"", "#SCOPE SELECTION [V]"},
    {"V", "Cycle scope: Off -> Beat -> Bar -> Pat"},
    {"F Z X C", "Move or extend scoped range"},
    {"4 / Q", "Quantize scoped notes"},
    {"5 / Y", "Copy scoped range to clipboard"},
    {"6 / D", "Duplicate scoped range"},
    {"7 / R", "Rotate scoped events left/right"},
    {"8 / BS", "Clear scoped notes or automation"},
    {"Ctrl+C/X/V", "Copy / cut / paste scoped range"},
};

constexpr HelpLine kLinesModOverlays[] = {
    {"", "#CHOOSERS & POPOVERS"},
    {"F / X", "Move selection up / down in list"},
    {"Z / C", "Switch column (Scale picker root/type)"},
    {"3 / 9", "Page list backward / forward"},
    {"Enter", "Confirm highlighted choice"},
    {"Esc", "Cancel and restore prior screen"},
    {"", "#ACTIVE CHOOSER TYPES"},
    {"Tools", "SEQ/PAT zoom, transpose, double, halve"},
    {"Scale", "PLAY root note & scale picker"},
    {"Auto", "AUTO parameter destination chooser"},
    {"Add Track", "TRACKS new Synth / Drum / MIDI track"},
    {"FX Load", "FX category & plugin slot browser"},
};

// Section 2: Ribbon Screens
constexpr HelpLine kLinesSeqPoly[] = {
    {"", "#SEQ [Q] POLY PIANO ROLL"},
    {"F / X", "Move pitch cursor up / down"},
    {"Z / C", "Move step cursor left / right"},
    {"Enter", "Toggle note at cursor pitch & step"},
    {"K B N M", "Adjust velocity, gate or micro-timing"},
    {"Ctrl+B/M", "Zoom piano roll out / in"},
    {"Ctrl+3/9", "Shift piano roll pitch +/- 1 octave"},
    {"Fn+L/M", "Page pitch up / down by 1 octave"},
    {"Fn+K/N", "Jump to current bar start / end"},
    {"Ctrl+D/H", "Double (2x) / Halve (1/2x) pattern"},
    {"Ctrl+BS", "Open Clear options (notes / auto)"},
    {"Tab", "Toggle ribbon focus vs grid"},
    {"4..8", "Softkeys: Prop, Aud, Tools, Flw, Clr"},
};

constexpr HelpLine kLinesSeqMono[] = {
    {"", "#SEQ [Q] MONO ACID SEQUENCER"},
    {"Z / C", "Select step left / right"},
    {"F / X", "Adjust step pitch or property"},
    {"Enter", "Toggle step gate on / off"},
    {"K B N M", "Edit pitch, gate, slide, accent"},
    {"Fn+K/N", "Jump to current bar start / end"},
    {"Ctrl+D/H", "Double (2x) / Halve (1/2x) pattern"},
    {"Ctrl+BS", "Open Clear options (notes / auto)"},
    {"V", "Cycle Beat / Bar / Pattern scope"},
    {"Tab", "Toggle ribbon focus vs grid"},
    {"4..8", "Softkeys: Prop, Aud, Tools, Flw, Clr"},
};

constexpr HelpLine kLinesSeqDrum[] = {
    {"", "#SEQ [Q] 8-LANE DRUM GRID"},
    {"F / X", "Select drum pad lane 1..8"},
    {"Z / C", "Move step cursor left / right"},
    {"Enter", "Toggle drum hit at lane & step"},
    {"K B N M", "Adjust hit velocity, flam or roll"},
    {"Fn+K/N", "Jump to current bar start / end"},
    {"Alt+Pads", "Mute or solo individual drum lanes"},
    {"Ctrl+D/H", "Double (2x) / Halve (1/2x) pattern"},
    {"Ctrl+BS", "Open Clear options (notes / auto)"},
    {"Tab", "Toggle ribbon focus vs grid"},
    {"4..8", "Softkeys: Prop, Aud, Tools, Flw, Clr"},
};

constexpr HelpLine kLinesPatBank[] = {
    {"", "#PAT [P] PATTERN BANK"},
    {"F Z X C", "Select pattern slot in bank grid"},
    {"Enter", "Queue selected pattern for playback"},
    {"3 / 9", "Page pattern banks"},
    {"Tab", "Switch focus to Pattern Chain pane"},
    {"Ctrl+D/H", "Double (2x) / Halve (1/2x) pattern"},
    {"D", "Duplicate selected pattern"},
    {"BS", "Clear or delete selected pattern"},
    {"4..8", "Softkeys: New, Dup, Tools, Chain, Clr"},
};

constexpr HelpLine kLinesPatChain[] = {
    {"", "#PAT [P] PATTERN CHAIN PANE"},
    {"F / X", "Select chain slot up / down"},
    {"K B N M", "Change slot pattern or repeat count"},
    {"3 / 9", "Scroll chain list"},
    {"Enter", "Jump playback to selected chain slot"},
    {"J", "Insert pattern into chain"},
    {"BS", "Remove highlighted chain slot"},
    {"Tab", "Return focus to Pattern Bank grid"},
    {"Esc", "Unwind to Pattern Bank pane"},
};

constexpr HelpLine kLinesAutoScreen[] = {
    {"", "#AUTO [A] AUTOMATION"},
    {"Tab", "Toggle parameter lane vs step graph"},
    {"Enter", "Open parameter destination chooser"},
    {"Z / C", "Move step cursor left / right"},
    {"F / X", "Select parameter or nudge point value"},
    {"K B N M", "Set automation value (coarse / fine)"},
    {"3 / 9", "Page bars backward / forward"},
    {"V", "Scope copy / duplicate / clear points"},
    {"BS", "Delete automation point at step"},
    {"4..8", "Softkeys: Lane, Smooth, Clear, Flw"},
};

constexpr HelpLine kLinesEngJuno[] = {
    {"", "#ENG [E] AMY JUNO-106 SYNTH"},
    {"F Z X C", "Select parameter card on page"},
    {"K B N M", "Adjust focused synth parameter"},
    {"3 / 9", "Page through Juno parameter banks"},
    {"Ctrl+P", "Open local Patch Manager"},
    {"4 ENG", "Open hierarchical ENG browser"},
    {"5 VCE", "Toggle Poly / Mono voice mode"},
    {"6 LRN", "MIDI Learn focused control (6 MAP)"},
    {"7 INT", "Reset parameter or init patch"},
    {"8 RTE", "Jump to track MIDI routing"},
    {"A", "Jump to AUTO for focused parameter"},
};

constexpr HelpLine kLinesEngDx7[] = {
    {"", "#ENG [E] AMY DX-7 FM SYNTH"},
    {"F Z X C", "Select DX-7 parameter card"},
    {"K B N M", "Adjust focused FM parameter"},
    {"3 / 9", "Page through DX-7 control banks"},
    {"Ctrl+P", "Patch Manager & DX-7 .syx import/exp"},
    {"4 ENG", "Browse DX-7 Banks 1-4 & user .syx"},
    {"5 VCE", "Toggle Poly / Mono voice mode"},
    {"6 LRN", "MIDI Learn focused control (6 MAP)"},
    {"7 INT", "Reset parameter or init DX-7 voice"},
    {"8 RTE", "Jump to track MIDI routing"},
    {"A", "Jump to AUTO for focused parameter"},
};

constexpr HelpLine kLinesEngDrum[] = {
    {"", "#ENG [E] DRUM KIT ENGINE"},
    {"F Z X C", "Select pad or voice parameter card"},
    {"K B N M", "Adjust pitch, decay, tone or level"},
    {"3 / 9", "Page drum voice controls"},
    {"Shift+Key", "Audition drum pads live"},
    {"Ctrl+P", "Save / load drum kit patches"},
    {"4 KIT", "Open ENG drum kit browser"},
    {"5 VCE", "Voice / polyphony settings"},
    {"6 LRN", "MIDI Learn focused pad control"},
    {"7 INT", "Reset pad parameters"},
    {"8 RTE", "Jump to drum MIDI map & routing"},
};

constexpr HelpLine kLinesEngLv2[] = {
    {"", "#ENG [E] LV2 PLUGIN INSTRUMENT"},
    {"F Z X C", "Select LV2 parameter card"},
    {"K B N M", "Adjust LV2 port value (coarse/fine)"},
    {"3 / 9", "Page through plugin parameter banks"},
    {"Ctrl+P", "Save / load LV2 user patches"},
    {"4 PLG", "Open ENG LV2 plugin & preset browser"},
    {"5 VCE", "Toggle Poly / Mono voice mode"},
    {"6 LRN", "MIDI Learn focused LV2 port"},
    {"7 SMP", "Load WAV sample (for samplv1)"},
    {"8 INT", "Reset plugin defaults"},
    {"A", "Jump to AUTO for focused LV2 port"},
};

constexpr HelpLine kLinesEngMidi[] = {
    {"", "#ENG [E] EXTERNAL MIDI TRACK"},
    {"F Z X C", "Select MIDI CC / channel card"},
    {"K B N M", "Adjust port, channel or CC value"},
    {"3 / 9", "Page external MIDI CC banks"},
    {"4 PRT", "Select MIDI output port"},
    {"5 CHN", "Cycle Send / Receive / Thru channel"},
    {"6 CC#", "Assign CC number for focused card"},
    {"7 SNC", "Toggle MIDI Clock sync output"},
    {"8 RTE", "Open full FX/Routing MIDI I/O page"},
};

constexpr HelpLine kLinesFxSlots[] = {
    {"", "#FX [R] INSERT SLOTS (PG 1/3)"},
    {"F / X", "Select FX slot or parameter"},
    {"Tab", "Toggle slot list vs parameter editor"},
    {"K B N M", "Adjust focused FX parameter"},
    {"3 / 9", "Switch FX page: Slots / Macros / MIDI"},
    {"4 BYP", "Bypass or enable focused FX slot"},
    {"5 LOD", "Load LV2 effect into slot"},
    {"6 MOV", "Reorder FX slot in insert chain"},
    {"7 INT", "Reset effect parameters"},
    {"8 REM", "Remove effect from slot"},
};

constexpr HelpLine kLinesFxMacros[] = {
    {"", "#FX [R] MACRO CONTROLS (PG 2/3)"},
    {"F Z X C", "Select macro card M1..M8"},
    {"K B N M", "Adjust macro value (multi-dest fanout)"},
    {"3 / 9", "Switch FX page: Slots / Macros / MIDI"},
    {"4 TGT", "Add or pick macro destination target"},
    {"5 LRN", "MIDI Learn CC to focused macro"},
    {"6 CLR", "Clear macro bindings"},
    {"7 8EN", "Toggle Unit 8Encoder hardware link"},
    {"8 DEF", "Reset macro to default value"},
};

constexpr HelpLine kLinesFxRouting[] = {
    {"", "#FX [R] MIDI ROUTING (PG 3/3)"},
    {"F Z X C", "Select routing card or drum pad map"},
    {"K B N M", "Change port, channel or note mapping"},
    {"3 / 9", "Switch FX page: Slots / Macros / MIDI"},
    {"4 PRT", "Select MIDI port"},
    {"5 CHN", "Cycle Send / Receive / Thru channel"},
    {"6 THR/MAP", "Toggle MIDI Thru or open Drum Map"},
    {"7 SNC", "Toggle MIDI Clock sync"},
    {"8 CC#", "Edit CC routing or In/Out drum map"},
};

constexpr HelpLine kLinesPlayScreen[] = {
    {"", "#PLAY [L] LIVE KEYBOARD"},
    {"Keys", "Play scale notes or 8 drum pads"},
    {"3 / 9", "Shift keyboard octave down / up"},
    {"1 / 2", "Switch active track while playing"},
    {"Tab", "Toggle keyboard vs softkey controls"},
    {"4 SCL", "Open Scale & Root picker overlay"},
    {"5 ROT", "Cycle root note directly"},
    {"6 LCH", "Toggle note latch (hold notes)"},
    {"7 STP", "Step-record into active pattern"},
    {"8 MTR", "Toggle live level meters"},
    {"Esc", "Close PLAY drawer to prior screen"},
};

// Section 3: Global Screens
constexpr HelpLine kLinesTracksScreen[] = {
    {"", "#TRACKS [T] PROJECT OVERVIEW"},
    {"F / X", "Select track row (live level meters)"},
    {"Z / C", "Adjust filter or track transpose"},
    {"K B N M", "Nondestructive track transpose (+/-)"},
    {"3 / 9", "Page track banks"},
    {"Enter", "Jump to SEQ for highlighted track"},
    {"Tab", "Toggle track filter bar vs list"},
    {"4..8", "Add, Reorder, Mute/Solo, Delete"},
    {"", "Start-pattern badge shows queued pat"},
};

constexpr HelpLine kLinesMixerScreen[] = {
    {"", "#MIXER [I] 8-CHANNEL CONSOLE"},
    {"Z / C", "Select channel strip 1..8"},
    {"F / X", "Switch Level vs Pan parameter"},
    {"K B N M", "Adjust strip Level, Pan or Master"},
    {"3 / 9", "Page 8-channel mixer banks"},
    {"Tab", "Toggle channel strips vs Master strip"},
    {"4..8", "Mute, Solo, Pan, Clear clip, WAV Rec"},
    {"Header", "Stereo master meter latches red clip"},
};

constexpr HelpLine kLinesSongScreen[] = {
    {"", "#SONG [S] ARRANGEMENT MATRIX"},
    {"F / X", "Select song section row"},
    {"Z / C", "Select track column across bank"},
    {"K B N M", "Assign pattern, >> or >>0 stop"},
    {"3 / 9", "Page track columns"},
    {"Tab", "Toggle section header vs cell grid"},
    {"4 +SCT", "Add new song section"},
    {"5 REN", "Rename section (in header focus)"},
    {"6 MOD", "Toggle Pattern vs Song playback mode"},
    {"7 LOP", "Toggle song loop"},
    {"8 DEL", "Delete section or WAV capture"},
};

constexpr HelpLine kLinesTimeDrawer[] = {
    {"", "#TIME [W] CLOCK & QUANTIZE"},
    {"F Z X C", "Select field across timing groups"},
    {"K B N M", "Adjust BPM, Swing, Metronome, Quant"},
    {"Tab", "Jump between the 3 field groups"},
    {"4..8", "Tap tempo, Metronome, Count-in, Mode"},
    {"", "#LIVE INPUT QUANTIZE"},
    {"Quant", "Off, 1/16, 1/8, 1/8T, 1/4 + Strength"},
    {"Launch Q", "Bar, Beat or Immediate pattern launch"},
    {"Esc / W", "Close TIME drawer to prior screen"},
};

constexpr HelpLine kLinesFilesScreen[] = {
    {"", "#FILES [O] PROJECTS & WAV"},
    {"Tab", "Toggle top tabs vs file list"},
    {"Z / C", "Switch tab: .0TR / TMPL / WAV / SETUP"},
    {"F / X", "Select file or template in list"},
    {"Enter", "Open project, load template, play WAV"},
    {"D", "Rename selected .0tr or .wav file"},
    {"BS", "Delete selected file (with confirm)"},
    {"7 STOP", "Stop active WAV audition playback"},
    {"Esc", "Stop WAV audition or return screen"},
};

constexpr HelpLine kLinesSetupScreen[] = {
    {"", "#SETUP [U] SYSTEM & THEME"},
    {"F / X", "Select setting row (Audio/MIDI/Theme)"},
    {"K B N M", "Change focused setting value"},
    {"Diag", "Live Battery, Audio, MIDI, 8Enc, CPU%"},
    {"Asterisk", "Orange * marks unsaved config edits"},
    {"4 LOG", "Open real-time MIDI LOG monitor"},
    {"5 AUDIO", "Test or restart audio device"},
    {"6 SCN", "Rescan external MIDI & 8Encoder"},
    {"7 SAVE", "Persist ~/.0lab.conf settings"},
    {"8 RST", "Revert unsaved draft edits"},
};

// Section 4: Phase 5 Tools
constexpr HelpLine kLinesEngBrowser[] = {
    {"", "#ENG HIERARCHICAL BROWSER"},
    {"Z / C", "Move to parent / child column"},
    {"F / X", "Select source, category, patch, preset"},
    {"Tab", "Expand / collapse detail inspector"},
    {"Space", "Audition highlighted instrument"},
    {"Enter", "Load selected engine / preset"},
    {"Esc", "Cancel and return to ENG"},
    {"", "Sources: AMY, Drums, LV2, MIDI, User"},
};

constexpr HelpLine kLinesPatchManager[] = {
    {"", "#PATCH MANAGER (Ctrl+P)"},
    {"F / X", "Select local patch or DX-7 .syx bank"},
    {"Z / C", "Navigate source / category columns"},
    {"Shift+Key", "Audition patch live while browsing"},
    {"Enter", "Load highlighted patch to track"},
    {"4..8", "Save, Load, Rename, Export .syx, Del"},
    {"Ctrl+Z/Y", "Undo / redo patch recall"},
    {"Esc", "Close Patch Manager"},
};

constexpr HelpLine kLinesLearnManager[] = {
    {"", "#MIDI LEARN MANAGER"},
    {"F / X", "Select CC assignment row"},
    {"K B N M", "Edit Depth, Offset, CC#, Ch, Src, Scp"},
    {"Tab", "Toggle channel filter vs table"},
    {"4 CHN", "Cycle channel filter (ALL / CH 1-16)"},
    {"5 LRN", "Arm MIDI Learn for new CC binding"},
    {"6 DEL", "Delete highlighted CC assignment"},
    {"7 SCP", "Toggle Global vs Track-local scope"},
    {"8 FLD", "Cycle editable field on row"},
    {"Ctrl+Z/Y", "Undo / redo assignment changes"},
    {"Esc", "Close Learn Manager"},
};

constexpr HelpLine kLinesMidiMonitor[] = {
    {"", "#REAL-TIME MIDI LOG (Ctrl+L)"},
    {"Tab", "Toggle event rows vs filter strip"},
    {"F / X", "Scroll rows or open filter menu"},
    {"Z / C", "Move across ENDPOINT / SRC / CH"},
    {"3 / 9", "Page older / newer event rows"},
    {"4", "Pause / resume live event scroll"},
    {"5 CLEAR", "Clear log history and reset filters"},
    {"6 RESET", "Reset all 5 filter axes (undoable)"},
    {"7 T:...", "Cycle Event Type (Notes/CC/Auto/Oth)"},
    {"8 DIR", "Cycle Direction (ALL / IN / OUT)"},
    {"Space / 0", "Transport & DUB/TAKE stay live"},
    {"Esc", "Close MIDI LOG (hold Esc to quit)"},
};

#define TOPIC(sec, id, toc, title, arr) \
    {sec, id, toc, title, arr, int(std::size(arr))}

constexpr HelpTopic kTopics[kTopicCount] = {
    TOPIC(0, "core_rules",     "Six Rules & Navigation",  "SIX RULES & NAVIGATION",  kLinesCoreRules),
    TOPIC(0, "core_transport", "Transport, Rec & System", "TRANSPORT, REC & SYSTEM", kLinesCoreTransport),
    TOPIC(1, "mod_shift_alt",  "Shift KEYB & Alt PERF",   "SHIFT KEYB & ALT PERF",   kLinesModShiftAlt),
    TOPIC(1, "mod_go_scope",   "GO [G] & Scope [V]",      "GO [G] & SCOPE [V]",      kLinesModGoScope),
    TOPIC(1, "mod_overlays",   "Choosers & Popovers",     "CHOOSERS & POPOVERS",     kLinesModOverlays),
    TOPIC(2, "seq_poly",       "SEQ [Q] Poly Piano Roll", "SEQ [Q] POLY PIANO ROLL", kLinesSeqPoly),
    TOPIC(2, "seq_mono",       "SEQ [Q] Mono Acid",       "SEQ [Q] MONO ACID",       kLinesSeqMono),
    TOPIC(2, "seq_drum",       "SEQ [Q] Drum Grid",       "SEQ [Q] DRUM GRID",       kLinesSeqDrum),
    TOPIC(2, "pat_bank",       "PAT [P] Pattern Bank",    "PAT [P] PATTERN BANK",    kLinesPatBank),
    TOPIC(2, "pat_chain",      "PAT [P] Pattern Chain",   "PAT [P] PATTERN CHAIN",   kLinesPatChain),
    TOPIC(2, "auto_screen",    "AUTO [A] Automation",     "AUTO [A] AUTOMATION",     kLinesAutoScreen),
    TOPIC(2, "eng_juno",       "ENG [E] AMY Juno Synth",  "ENG [E] AMY JUNO SYNTH",  kLinesEngJuno),
    TOPIC(2, "eng_dx7",        "ENG [E] AMY DX-7 FM",     "ENG [E] AMY DX-7 FM",     kLinesEngDx7),
    TOPIC(2, "eng_drum",       "ENG [E] Drum Engine",     "ENG [E] DRUM ENGINE",     kLinesEngDrum),
    TOPIC(2, "eng_lv2",        "ENG [E] LV2 Plugin",      "ENG [E] LV2 PLUGIN",      kLinesEngLv2),
    TOPIC(2, "eng_midi",       "ENG [E] External MIDI",   "ENG [E] EXTERNAL MIDI",   kLinesEngMidi),
    TOPIC(2, "fx_slots",       "FX [R] Insert Slots",     "FX [R] INSERT SLOTS",     kLinesFxSlots),
    TOPIC(2, "fx_macros",      "FX [R] Macro Controls",   "FX [R] MACRO CONTROLS",   kLinesFxMacros),
    TOPIC(2, "fx_routing",     "FX [R] MIDI Routing",     "FX [R] MIDI ROUTING",     kLinesFxRouting),
    TOPIC(2, "play_screen",    "PLAY [L] Live Keyboard",  "PLAY [L] LIVE KEYBOARD",  kLinesPlayScreen),
    TOPIC(3, "tracks_screen",  "TRACKS [T] Overview",     "TRACKS [T] OVERVIEW",     kLinesTracksScreen),
    TOPIC(3, "mixer_screen",   "MIXER [I] Console",       "MIXER [I] CONSOLE",       kLinesMixerScreen),
    TOPIC(3, "song_screen",    "SONG [S] Arrangement",    "SONG [S] ARRANGEMENT",    kLinesSongScreen),
    TOPIC(3, "time_drawer",    "TIME [W] Clock & Quant",  "TIME [W] CLOCK & QUANT",  kLinesTimeDrawer),
    TOPIC(3, "files_screen",   "FILES [O] Projects/WAV",  "FILES [O] PROJECTS & WAV",kLinesFilesScreen),
    TOPIC(3, "setup_screen",   "SETUP [U] System/Theme",  "SETUP [U] SYSTEM & THEME",kLinesSetupScreen),
    TOPIC(4, "eng_browser",    "ENG Browser",             "ENG BROWSER",             kLinesEngBrowser),
    TOPIC(4, "patch_manager",  "Patch Manager (Ctrl+P)",  "PATCH MANAGER (Ctrl+P)",  kLinesPatchManager),
    TOPIC(4, "learn_manager",  "MIDI Learn Manager",      "MIDI LEARN MANAGER",      kLinesLearnManager),
    TOPIC(4, "midi_monitor",   "MIDI LOG (Ctrl+L)",       "MIDI LOG (Ctrl+L)",       kLinesMidiMonitor),
};
#undef TOPIC

struct TocEntry {
    bool is_section;
    int index; // section index or topic index
};

std::array<TocEntry, kSectionCount + kTopicCount> build_toc() {
    std::array<TocEntry, kSectionCount + kTopicCount> out{};
    int pos = 0;
    for (int s = 0; s < kSectionCount; ++s) {
        out[pos++] = {true, s};
        for (int t = 0; t < kTopicCount; ++t) {
            if (kTopics[t].section == s) out[pos++] = {false, t};
        }
    }
    return out;
}

const auto kToc = build_toc();
constexpr int kTocRowCount = kSectionCount + kTopicCount;

int first_topic_in_section(int section) {
    section = std::clamp(section, 0, kSectionCount - 1);
    for (int t = 0; t < kTopicCount; ++t)
        if (kTopics[t].section == section) return t;
    return 0;
}

int toc_row_for_topic(int topic) {
    for (int r = 0; r < kTocRowCount; ++r)
        if (!kToc[r].is_section && kToc[r].index == topic) return r;
    return 1;
}

void ensure_toc_visible(int& scroll, int topic) {
    const int row = toc_row_for_topic(topic);
    const int desired_top = (row > 0 && kToc[row - 1].is_section) ? row - 1 : row;
    if (desired_top < scroll) scroll = desired_top;
    if (row >= scroll + HelpView::kVisibleRows) scroll = row - HelpView::kVisibleRows + 1;
    scroll = std::clamp(scroll, 0, std::max(0, kTocRowCount - HelpView::kVisibleRows));
}
} // namespace

std::pair<int, std::string> TrackViewModel::detect_help_context() const {
    if (scale_picker_) return {kModOverlays, "PLAY / SCALE PICKER"};
    if (tools_chooser_) return {kModOverlays, "TOOLS CHOOSER"};
    if (auto_chooser_) return {kModOverlays, "AUTO PARAMETER CHOOSER"};
    if (tracks_add_choice_) return {kModOverlays, "ADD TRACK CHOOSER"};
    if (plugin_category_ || native_category_) return {kModOverlays, "CATEGORY CHOOSER"};
    if (fx_destination_ >= 0 || browser_ == Browser::Macro) return {kModOverlays, "MACRO TARGET CHOOSER"};
    if (browser_ == Browser::Fx) return {kModOverlays, "FX SLOT BROWSER"};
    if (midi_monitor_.visible) return {kMidiMonitor, "MIDI LOG"};
    if (browser_ == Browser::PatchManager) return {kPatchManager, "PATCH MANAGER"};
    if (browser_ == Browser::LearnManager) return {kLearnManager, "LEARN MANAGER"};
    if (browser_ == Browser::EngBrowser) return {kEngBrowser, "ENG BROWSER"};
    if (page_ == Screen::TimeDrawer) return {kTimeDrawer, "TIME DRAWER"};
    if (page_ == Screen::Play) return {kPlayScreen, play_controls_ ? "PLAY CONTROLS" : "PLAY KEYBOARD"};
    switch (page_) {
        case Screen::Seq: {
            SeqViewMode mode = SeqViewMode::Poly;
            app_.inspect_polyphonic([&](const auto& s) {
                const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
                if (part) mode = part->engine.type == TrackType::Drums ? SeqViewMode::Drum :
                    part->voice == VoiceMode::Mono ? SeqViewMode::Mono : SeqViewMode::Poly;
            });
            if (mode == SeqViewMode::Drum) return {kSeqDrum, "SEQ DRUM"};
            if (mode == SeqViewMode::Mono) return {kSeqMono, "SEQ MONO"};
            return {kSeqPoly, "SEQ POLY"};
        }
        case Screen::Pat:
            return second_pane_ ? std::pair<int, std::string>{kPatChain, "PAT CHAIN"}
                                : std::pair<int, std::string>{kPatBank, "PAT BANK"};
        case Screen::Auto:
            return {kAutoScreen, second_pane_ ? "AUTO GRAPH" : "AUTO LANES"};
        case Screen::Eng: {
            int topic = kEngJuno;
            std::string label = "ENG JUNO";
            app_.inspect_polyphonic([&](const auto& s) {
                const int slot = lab_track_find(&s.seq.project, selected_);
                const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
                if (!part || slot < 0) return;
                if (part->engine.type == TrackType::Midi) {
                    topic = kEngMidi; label = "ENG MIDI";
                } else if (part->engine.type == TrackType::Drums) {
                    topic = kEngDrum; label = "ENG DRUM";
                } else if (part->engine.type == TrackType::Plugin) {
                    topic = kEngLv2; label = "ENG LV2";
                } else {
                    const auto& track = s.seq.project.tracks[slot];
                    if (amy_patch_family(track.patch) == AMY_FAMILY_DX7) {
                        topic = kEngDx7; label = "ENG DX-7";
                    } else {
                        topic = kEngJuno; label = "ENG JUNO";
                    }
                }
            });
            return {topic, label};
        }
        case Screen::RouteFx:
            if (fx_page_ == 1) return {kFxMacros, "FX MACROS"};
            if (fx_page_ == 2) return {kFxRouting, "FX MIDI I/O"};
            return {kFxSlots, fx_parameter_focus_ ? "FX PARAMS" : "FX SLOTS"};
        case Screen::Tracks:
            return {kTracksScreen, tracks_filter_focus_ ? "TRACKS FILTER" : tracks_reorder_ ? "TRACKS REORDER" : "TRACKS"};
        case Screen::Mixer:
            return {kMixerScreen, second_pane_ ? "MIXER MASTER" : "MIXER STRIPS"};
        case Screen::Song:
            return {kSongScreen, song_header_focus_ ? "SONG HEADER" : "SONG MATRIX"};
        case Screen::Files:
            return {kFilesScreen, file_tabs_focus_ ? "FILES TABS" : "FILES LIST"};
        case Screen::Setup:
            return {kSetupScreen, "SETUP"};
        default:
            return {kCoreRules, "CORE"};
    }
}

void TrackViewModel::toggle_help() {
    if (help_.visible) {
        help_.visible = false;
        return;
    }
    const auto [topic, label] = detect_help_context();
    help_.visible = true;
    help_.toc_focus = false;
    help_.topic = std::clamp(topic, 0, kTopicCount - 1);
    help_.context_topic = help_.topic;
    help_.context_label = label;
    help_.toc_cursor = help_.topic;
    help_.body_scroll = 0;
    help_.toc_scroll = 0;
    ensure_toc_visible(help_.toc_scroll, help_.toc_cursor);
}

bool TrackViewModel::help_input(app::InputCommand command) {
    if (command.action == InputAction::System && command.value == int(platform::kKeyHelp)) {
        if (confirming() || naming()) return true;
        toggle_help();
        return true;
    }
    if (!help_.visible) return false;
    switch (command.action) {
        case InputAction::Panic:
        case InputAction::QuitRequested:
            help_.visible = false;
            return false;
        case InputAction::Reset:
        case InputAction::NoteUp:
            return false;
        case InputAction::TrackMute:
        case InputAction::PadMute:
            return command.mute_phase != app::MutePhase::Finish && command.mute_phase != app::MutePhase::Restore;
        case InputAction::Unwind:
            help_.visible = false;
            return true;
        case InputAction::Pane:
            help_.toc_focus = !help_.toc_focus;
            if (help_.toc_focus) {
                help_.toc_cursor = help_.topic;
                ensure_toc_visible(help_.toc_scroll, help_.toc_cursor);
            }
            return true;
        case InputAction::Steer: {
            const int key = command.value;
            if (help_.toc_focus) {
                if (key == 'f') {
                    help_.toc_cursor = std::max(0, help_.toc_cursor - 1);
                    ensure_toc_visible(help_.toc_scroll, help_.toc_cursor);
                } else if (key == 'x') {
                    help_.toc_cursor = std::min(kTopicCount - 1, help_.toc_cursor + 1);
                    ensure_toc_visible(help_.toc_scroll, help_.toc_cursor);
                } else if (key == 'z' || key == 'c') {
                    const int cur_sec = kTopics[help_.toc_cursor].section;
                    const int next_sec = std::clamp(cur_sec + (key == 'c' ? 1 : -1), 0, kSectionCount - 1);
                    help_.toc_cursor = first_topic_in_section(next_sec);
                    ensure_toc_visible(help_.toc_scroll, help_.toc_cursor);
                } else if (key == '\n') {
                    help_.topic = help_.toc_cursor;
                    help_.body_scroll = 0;
                    help_.toc_focus = false;
                }
            } else {
                const int max_scroll = std::max(0, kTopics[help_.topic].line_count - HelpView::kVisibleRows);
                if (key == 'f') {
                    help_.body_scroll = std::max(0, help_.body_scroll - 1);
                } else if (key == 'x') {
                    help_.body_scroll = std::min(max_scroll, help_.body_scroll + 1);
                } else if (key == 'z' || key == 'c') {
                    const int cur_sec = kTopics[help_.topic].section;
                    const int next_sec = std::clamp(cur_sec + (key == 'c' ? 1 : -1), 0, kSectionCount - 1);
                    help_.topic = first_topic_in_section(next_sec);
                    help_.toc_cursor = help_.topic;
                    help_.body_scroll = 0;
                    ensure_toc_visible(help_.toc_scroll, help_.toc_cursor);
                }
            }
            return true;
        }
        case InputAction::PageStep: {
            const int dir = command.value < 0 ? -1 : 1;
            if (help_.toc_focus) {
                help_.toc_cursor = std::clamp(help_.toc_cursor + dir * (HelpView::kVisibleRows - 1), 0, kTopicCount - 1);
                ensure_toc_visible(help_.toc_scroll, help_.toc_cursor);
            } else {
                const int max_scroll = std::max(0, kTopics[help_.topic].line_count - HelpView::kVisibleRows);
                help_.body_scroll = std::clamp(help_.body_scroll + dir * HelpView::kVisibleRows, 0, max_scroll);
            }
            return true;
        }
        default:
            return true; // Strict modal isolation: block all underlying commands.
    }
}

void TrackViewModel::help_view(TrackView& v) const {
    auto& h = v.help;
    h.visible = help_.visible;
    if (!h.visible) return;
    const int topic_idx = std::clamp(help_.topic, 0, kTopicCount - 1);
    const auto& topic = kTopics[topic_idx];
    const auto& sec = kSections[topic.section];
    h.toc_focus = help_.toc_focus;
    h.topic_id = topic.id;
    h.context_label = help_.context_label;
    if (help_.toc_focus) {
        const int cur_idx = std::clamp(help_.toc_cursor, 0, kTopicCount - 1);
        h.section_title = kSections[kTopics[cur_idx].section].title;
        h.topic_title = "SECTION INDEX (TOC)";
        h.total_rows = kTocRowCount;
        h.first_row = std::clamp(help_.toc_scroll, 0, std::max(0, kTocRowCount - HelpView::kVisibleRows));
        h.row_count = std::min(HelpView::kVisibleRows, kTocRowCount - h.first_row);
        h.position_label = std::to_string(cur_idx + 1) + "/" + std::to_string(kTopicCount);
        h.page_back = h.first_row > 0;
        h.page_forward = h.first_row + HelpView::kVisibleRows < kTocRowCount;
        for (int i = 0; i < h.row_count; ++i) {
            const auto& entry = kToc[h.first_row + i];
            auto& row = h.rows[i];
            row = {};
            if (entry.is_section) {
                row.section = true;
                row.text = std::to_string(entry.index + 1) + ". " + kSections[entry.index].title;
            } else {
                row.section = false;
                row.selected = entry.index == cur_idx;
                row.current = entry.index == help_.context_topic;
                row.text = kTopics[entry.index].toc_title;
            }
        }
    } else {
        h.section_title = sec.title;
        h.topic_title = topic.title;
        h.total_rows = topic.line_count;
        const int max_scroll = std::max(0, topic.line_count - HelpView::kVisibleRows);
        h.first_row = std::clamp(help_.body_scroll, 0, max_scroll);
        h.row_count = std::min(HelpView::kVisibleRows, topic.line_count - h.first_row);
        const int total_pages = std::max(1, (topic.line_count + HelpView::kVisibleRows - 1) / HelpView::kVisibleRows);
        const int cur_page = std::min(total_pages, h.first_row / HelpView::kVisibleRows + 1);
        h.position_label = "PG " + std::to_string(cur_page) + "/" + std::to_string(total_pages);
        h.page_back = h.first_row > 0;
        h.page_forward = h.first_row + HelpView::kVisibleRows < topic.line_count;
        for (int i = 0; i < h.row_count; ++i) {
            const auto& line = topic.lines[h.first_row + i];
            auto& row = h.rows[i];
            row = {};
            row.key = line.key;
            if (line.key[0] == '\0' && line.text[0] == '#') {
                row.section = true;
                row.text = line.text + 1;
            } else {
                row.text = line.text;
            }
        }
    }
}
} // namespace viewmodel
