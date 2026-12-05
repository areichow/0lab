#include "miniacid_engine.h"
#include "rate_scaling.h"

#include <math.h>
#include <stdlib.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <new>
#include <string>

#include "../miniacid_config.h"

namespace {
constexpr int kDrumKickVoice = 0;
constexpr int kDrumSnareVoice = 1;
constexpr int kDrumHatVoice = 2;
constexpr int kDrumOpenHatVoice = 3;
constexpr int kDrumMidTomVoice = 4;
constexpr int kDrumHighTomVoice = 5;
constexpr int kDrumRimVoice = 6;
constexpr int kDrumClapVoice = 7;
const char* const kDrumEngineOptions[] = {"808", "909", "606", "808 Early", "CR-78", "6W6", "8W8", "9W9"};
constexpr int kDrumEngineOptionCount = sizeof(kDrumEngineOptions) / sizeof(*kDrumEngineOptions);

SynthPattern makeEmptySynthPattern() {
  SynthPattern pattern{};
  for (int i = 0; i < SynthPattern::kSteps; ++i) {
    pattern.steps[i].note = -1;
    pattern.steps[i].accent = false;
    pattern.steps[i].slide = false;
  }
  for (int p = 0; p < static_cast<int>(TB303ParamId::Count); ++p) {
    pattern.automation[p].clear();
  }
  return pattern;
}

DrumPatternSet makeEmptyDrumPatternSet() {
  DrumPatternSet set{};
  for (int v = 0; v < DrumPatternSet::kVoices; ++v) {
    for (int s = 0; s < DrumPattern::kSteps; ++s) {
      set.voices[v].steps[s].hit = false;
    }
  }
  for (int s = 0; s < DrumPattern::kSteps; ++s) {
    set.accents[s] = false;
  }
  for (int i = 0; i < static_cast<int>(DrumAutomationParamId::Count); ++i) {
    set.automation[i].clear();
  }
  return set;
}

const SynthPattern kEmptySynthPattern = makeEmptySynthPattern();
const DrumPatternSet kEmptyDrumPatternSet = makeEmptyDrumPatternSet();
constexpr float kAutomationValueScale = 1.0f / 255.0f;

std::string toLowerCopy(std::string value) {
  for (char& ch : value) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return value;
}

// IDs 0–2 were the options in scenes written before the AJR port.
constexpr int kLegacySoundOptionCount = 3;

void upgradeSoundLane(AutomationLane& lane, const Parameter& param, bool sampleLegacySteps) {
  if (!lane.hasOptions()) {
    if (!lane.nodeCount) return;
    AutomationNode nodes[std::max(kAutomationMaxNodes, kSequencerSteps)];
    int count = lane.nodeCount;
    if (sampleLegacySteps) {
      count = sampleLegacyDrumKit(lane, nodes);
    } else {
      for (int i = 0; i < count; ++i) {
        nodes[i] = lane.nodes()[i];
        nodes[i].y = legacySoundOptionIndex(nodes[i].y);
      }
    }
    lane.replaceWithOptions(param, nodes, count);
    return;
  }

  // Keep old lane indices and aliases. Append new options without rewriting
  // existing nodes, including lanes whose labels were saved in another order.
  for (int i = kLegacySoundOptionCount; i < param.optionCount() && lane.optionCount < kAutomationMaxOptions; ++i) {
    const char* label = param.optionLabelAt(i);
    bool present = false;
    for (int j = 0; j < lane.optionCount; ++j) {
      const char* saved = lane.optionLabelAt(j);
      if (saved && std::strcmp(saved, label) == 0) {
        present = true;
        break;
      }
    }
    if (!present) lane.setOptionLabel(lane.optionCount, label);
  }
}

void upgradeSynthSoundLanes(MiniAcid& engine, SynthPattern& pattern, int voiceIndex) {
  for (TB303ParamId id : {TB303ParamId::Oscillator, TB303ParamId::FilterType}) {
    auto& lane = pattern.automation[static_cast<int>(id)];
    const auto& control = engine.parameter303(id, voiceIndex);
    upgradeSoundLane(lane, control, false);
    lane.resolveOptions(control);
  }
  for (TB303ParamId id : {TB303ParamId::Delay, TB303ParamId::Distortion}) {
    pattern.automation[static_cast<int>(id)].resolveOptions(engine.parameter303(id, voiceIndex));
  }
}

void copyAutomationLane(const AutomationLane* src, AutomationLane& dst) {
  dst.clear();
  if (!src) return;
  dst.enabled = src->enabled;
  if (src->optionCount > 0) {
    const char* labels[kAutomationMaxOptions]{};
    int limit = src->optionCount;
    if (limit > kAutomationMaxOptions) limit = kAutomationMaxOptions;
    for (int i = 0; i < limit; ++i) {
      labels[i] = src->optionLabelAt(i);
    }
    dst.setOptions(labels, limit);
    std::copy_n(src->nativeOptions, limit, dst.nativeOptions);
  }
  if (src->nodeCount == 0) return;
  if (!dst.ensureCapacity(src->nodeCount)) return;
  AutomationNode* dst_nodes = dst.nodes();
  const AutomationNode* src_nodes = src->nodes();
  if (!dst_nodes || !src_nodes) return;
  for (int i = 0; i < src->nodeCount; ++i) {
    dst_nodes[i] = src_nodes[i];
  }
  dst.nodeCount = src->nodeCount;
}
}

TempoDelay::TempoDelay(float sampleRate)
  : buffer(),
    writeIndex(0),
    delaySamples(1),
    sampleRate(0.0f),
    maxDelaySamples(0),
    beats(0.25f),
    mix(0.35f),
    feedback(0.45f),
    enabled(false) {
  setSampleRate(sampleRate);
  reset();
}

void TempoDelay::reset() {
  if (buffer.empty())
    return;
  std::fill(buffer.begin(), buffer.end(), 0.0f);
  writeIndex = 0;
  if (delaySamples < 1)
    delaySamples = 1;
  if (delaySamples >= maxDelaySamples)
    delaySamples = maxDelaySamples - 1;
}

void TempoDelay::setSampleRate(float sr) {
  if (sr <= 0.0f) sr = 44100.0f;
  sampleRate = sr;
  maxDelaySamples = static_cast<int>(sampleRate * kMaxDelaySeconds);
  if (maxDelaySamples < 1)
    maxDelaySamples = 1;
  buffer.assign(static_cast<size_t>(maxDelaySamples), 0.0f);
  if (delaySamples >= maxDelaySamples)
    delaySamples = maxDelaySamples - 1;
  if (delaySamples < 1)
    delaySamples = 1;
}

void TempoDelay::setBpm(float bpm) {
  if (bpm < 40.0f)
    bpm = 40.0f;
  float secondsPerBeat = 60.0f / bpm;
  float delaySeconds = secondsPerBeat * beats;
  int samples = static_cast<int>(delaySeconds * sampleRate);
  if (samples < 1)
    samples = 1;
  if (samples >= maxDelaySamples)
    samples = maxDelaySamples - 1;
  delaySamples = samples;
}

void TempoDelay::setBeats(float b) {
  if (b < 0.125f)
    b = 0.125f;
  beats = b;
}

void TempoDelay::setMix(float m) {
  if (m < 0.0f)
    m = 0.0f;
  if (m > 1.0f)
    m = 1.0f;
  mix = m;
}

void TempoDelay::setFeedback(float fb) {
  if (fb < 0.0f)
    fb = 0.0f;
  if (fb > 0.95f)
    fb = 0.95f;
  feedback = fb;
}

void TempoDelay::setEnabled(bool on) { enabled = on; }

bool TempoDelay::isEnabled() const { return enabled; }

float TempoDelay::process(float input) {
  if (!enabled || buffer.empty()) {
    return input;
  }

  int readIndex = writeIndex - delaySamples;
  if (readIndex < 0)
    readIndex += maxDelaySamples;

  float delayed = buffer[readIndex];
  buffer[writeIndex] = input + delayed * feedback;

  writeIndex++;
  if (writeIndex >= maxDelaySamples)
    writeIndex = 0;

  return input + delayed * mix;
}

MiniAcid::MiniAcid(float sampleRate, SceneStorage* sceneStorage)
  : schwung606_(sampleRate > 0.f ? sampleRate : 44100.f),
    schwung808_(sampleRate > 0.f ? sampleRate : 44100.f),
    schwung909_(sampleRate > 0.f ? sampleRate : 44100.f),
    voice303(sampleRate),
    voice3032(sampleRate),
    sampleRateValue(sampleRate),
    drumEngineName_("808"),
    sceneStorage_(sceneStorage),
    playing(false),
    mute303(false),
    mute303_2(false),
    muteKick(false),
    muteSnare(false),
    muteHat(false),
    muteOpenHat(false),
    muteMidTom(false),
    muteHighTom(false),
    muteRim(false),
    muteClap(false),
    delay303Enabled(false),
    delay3032Enabled(false),
    distortion303Enabled(false),
    distortion3032Enabled(false),
    bpmValue(100.0f),
    currentStepIndex(-1),
    samplesIntoStep(0),
    samplesPerStep(0.0f),
    songMode_(false),
    drumCycleIndex_(0),
    songPlayheadPosition_(0),
    patternModeDrumPatternIndex_(0),
    patternModeDrumBankIndex_(0),
    patternModeSynthPatternIndex_{0, 0},
    patternModeSynthBankIndex_{0, 0},
    delay303(sampleRate),
    delay3032(sampleRate),
    distortion303(),
    distortion3032(),
    drumDistortion(),
    drumCompressor(),
    drumTransientShaper(),
    drumReverb() {
  if (sampleRateValue <= 0.0f) sampleRateValue = 44100.0f;
  drumEngineName_.reserve(sizeof("808 Early"));
  drumEngineName_ = kDrumEngineOptions[0];
  createDrumEngine(DrumEngineType::TR808);
  automationSampleStride_ = std::max(1L, std::lround(
      MINIACID_AUTOMATION_SAMPLE_STRIDE * sampleRateValue / kReferenceSampleRate));
  drumCompressor.setSampleRate(sampleRateValue);
  drumTransientShaper.setSampleRate(sampleRateValue);
  drumReverb.setSampleRate(sampleRateValue);
  reset();
}


void MiniAcid::init() {

  kitBase_.resize(kitParameters().size());
  kitLive_.assign(kitParameters().size(), -1.f);
  kitAtFactory_.assign(kitParameters().size(), true);
  kitBaseAuthored_.assign(kitParameters().size(), false);
  kitAutomationTick_.assign(kitParameters().size(), 0);
  for (int engine = 0; engine < kDrumEngineOptionCount; ++engine) kitParameterRange(engine);
  params[static_cast<int>(MiniAcidParamId::MainVolume)] = Parameter("vol", "", 0.0f, 1.0f, 0.8f, 1.0f / 128);
  params[static_cast<int>(MiniAcidParamId::DrumEngine)] =
    Parameter("eng", "", kDrumEngineOptions, kDrumEngineOptionCount, 0);
  params[static_cast<int>(MiniAcidParamId::DrumVolume)] =
    Parameter("dvol", "", 0.0f, 1.0f, 1.0f, 1.0f / 128);
  params[static_cast<int>(MiniAcidParamId::DrumDistortion)] =
    Parameter("dist", "", 0.0f, 1.0f, 0.0f, 1.0f / 128);
  params[static_cast<int>(MiniAcidParamId::DrumCompression)] =
    Parameter("comp", "", 0.0f, 1.0f, 0.0f, 1.0f / 128);
  params[static_cast<int>(MiniAcidParamId::DrumTransientAttack)] =
    Parameter("atk", "", -1.0f, 1.0f, 0.0f, 1.0f / 128);
  params[static_cast<int>(MiniAcidParamId::DrumTransientSustain)] =
    Parameter("sus", "", -1.0f, 1.0f, 0.0f, 1.0f / 128);
  params[static_cast<int>(MiniAcidParamId::DrumReverbMix)] =
    Parameter("rvb", "", 0.0f, 1.0f, 0.0f, 1.0f / 128);
  params[static_cast<int>(MiniAcidParamId::DrumReverbDecay)] =
    Parameter("rdec", "", 0.0f, 1.0f, 0.3f, 1.0f / 128);
  for (size_t index = 0; index < globalBase_.size(); ++index) globalBase_[index] = params[index].value();
  updateDrumDistortion(params[static_cast<int>(MiniAcidParamId::DrumDistortion)].value());
  updateDrumCompression(params[static_cast<int>(MiniAcidParamId::DrumCompression)].value());
  updateDrumTransientAttack(params[static_cast<int>(MiniAcidParamId::DrumTransientAttack)].value());
  updateDrumTransientSustain(params[static_cast<int>(MiniAcidParamId::DrumTransientSustain)].value());
  updateDrumReverbMix(params[static_cast<int>(MiniAcidParamId::DrumReverbMix)].value());
  updateDrumReverbDecay(params[static_cast<int>(MiniAcidParamId::DrumReverbDecay)].value());

  // maybe move everything from the constructor here later
  if (sceneStorage_) sceneStorage_->initializeStorage();
  loadSceneFromStorage();
  reset();
  applySceneStateFromManager();
}

void MiniAcid::reset() {
  voice303.reset();
  voice3032.reset();
  // make the second voice have different params
  voice3032.adjustParameter(TB303ParamId::Cutoff, -3);
  voice3032.adjustParameter(TB303ParamId::Resonance, -3);
  voice3032.adjustParameter(TB303ParamId::EnvAmount, -1);
  drums->reset();
  lastDrumMix_ = drumSwitchOffset_ = 0.f;
  playing = false;
  mute303 = false;
  mute303_2 = false;
  muteKick = false;
  muteSnare = false;
  muteHat = false;
  muteOpenHat = false;
  muteMidTom = false;
  muteHighTom = false;
  muteRim = false;
  muteClap = false;
  delay303Enabled = false;
  delay3032Enabled = false;
  distortion303Enabled = false;
  distortion3032Enabled = false;
  bpmValue = 100.0f;
  currentStepIndex = -1;
  samplesIntoStep = 0;
  updateSamplesPerStep();
  delay303.reset();
  delay303.setBeats(0.5f); // eighth note
  delay303.setMix(0.25f);
  delay303.setFeedback(0.35f);
  delay303.setEnabled(delay303Enabled);
  delay303.setBpm(bpmValue);
  delay3032.reset();
  delay3032.setBeats(0.5f);
  delay3032.setMix(0.22f);
  delay3032.setFeedback(0.32f);
  delay3032.setEnabled(delay3032Enabled);
  delay3032.setBpm(bpmValue);
  distortion303.setEnabled(distortion303Enabled);
  distortion3032.setEnabled(distortion3032Enabled);
  drumDistortion.setEnabled(false);
  drumDistortion.setMix(0.0f);
  drumDistortion.setDrive(1.0f);
  drumCompressor.setEnabled(false);
  drumCompressor.setMix(0.0f);
  drumCompressor.setAmount(0.0f);
  drumTransientShaper.reset();
  drumReverb.reset();
  lastBufferCount = 0;
  for (int i = 0; i < AUDIO_BUFFER_SAMPLES; ++i) lastBuffer[i] = 0;
  automationSampleCountdown_ = 0;
  songMode_ = false;
  songPlayheadPosition_ = 0;
  patternModeDrumPatternIndex_ = 0;
  patternModeSynthPatternIndex_[0] = 0;
  patternModeSynthPatternIndex_[1] = 0;
}

void MiniAcid::start() {
  playing = true;
  currentStepIndex = -1;
  samplesIntoStep = samplesPerStep;
  automationSampleCountdown_ = 0;
  if (songMode_) {
    songPlayheadPosition_ = clampSongPosition(sceneManager_.getSongPosition());
    sceneManager_.setSongPosition(songPlayheadPosition_);
    applySongPositionSelection();
  }
}

void MiniAcid::stop() {
  playing = false;
  currentStepIndex = -1;
  samplesIntoStep = 0;
  if (!externalHeld_[0]) voice303.release();
  if (!externalHeld_[1]) voice3032.release();
  selectDrumEngine(baseKitIndex_);
  restoreKitBase();
  for (int voice = 0; voice < 2; ++voice)
    for (int param = 0; param < static_cast<int>(TB303ParamId::Count); ++param)
      apply303Parameter(static_cast<TB303ParamId>(param), synthBase_[voice][param], voice);
  for (int param = static_cast<int>(MiniAcidParamId::DrumVolume);
       param < static_cast<int>(MiniAcidParamId::Count); ++param) {
    if (params[param].value() != globalBase_[param])
      applyParameter(static_cast<MiniAcidParamId>(param), globalBase_[param]);
  }
  drums->reset();
  if (songMode_) {
    sceneManager_.setSongPosition(clampSongPosition(songPlayheadPosition_));
  }

  saveSceneToStorage();
}

void MiniAcid::setBpm(float bpm) {
  bpmValue = bpm;
  if (bpmValue < 40.0f)
    bpmValue = 40.0f;
  if (bpmValue > 200.0f)
    bpmValue = 200.0f;
  updateSamplesPerStep();
  delay303.setBpm(bpmValue);
  delay3032.setBpm(bpmValue);
  schwung606_.setBpm(bpmValue);
  schwung808_.setBpm(bpmValue);
  schwung909_.setBpm(bpmValue);
}

float MiniAcid::bpm() const { return bpmValue; }
float MiniAcid::sampleRate() const { return sampleRateValue; }

bool MiniAcid::isPlaying() const { return playing; }

int MiniAcid::currentStep() const { return currentStepIndex; }

float MiniAcid::currentStepProgress() const {
  if (samplesPerStep <= 0.0f) return 0.0f;
  float frac = static_cast<float>(samplesIntoStep) / samplesPerStep;
  if (frac < 0.0f) frac = 0.0f;
  if (frac > 1.0f) frac = 1.0f;
  return frac;
}

int MiniAcid::currentDrumPatternIndex() const {
  return sceneManager_.getCurrentDrumPatternIndex();
}

int MiniAcid::current303PatternIndex(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  return sceneManager_.getCurrentSynthPatternIndex(idx);
}

int MiniAcid::currentDrumBankIndex() const {
  return sceneManager_.getCurrentBankIndex(0);
}

int MiniAcid::current303BankIndex(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  return sceneManager_.getCurrentBankIndex(idx + 1);
}

bool MiniAcid::is303Muted(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  return idx == 0 ? mute303 : mute303_2;
}
bool MiniAcid::isKickMuted() const { return muteKick; }
bool MiniAcid::isSnareMuted() const { return muteSnare; }
bool MiniAcid::isHatMuted() const { return muteHat; }
bool MiniAcid::isOpenHatMuted() const { return muteOpenHat; }
bool MiniAcid::isMidTomMuted() const { return muteMidTom; }
bool MiniAcid::isHighTomMuted() const { return muteHighTom; }
bool MiniAcid::isRimMuted() const { return muteRim; }
bool MiniAcid::isClapMuted() const { return muteClap; }
bool MiniAcid::is303DelayEnabled(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  return idx == 0 ? delay303Enabled : delay3032Enabled;
}
bool MiniAcid::is303DistortionEnabled(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  return idx == 0 ? distortion303Enabled : distortion3032Enabled;
}
const Parameter& MiniAcid::parameter303(TB303ParamId id, int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  return idx == 0 ? voice303.parameter(id) : voice3032.parameter(id);
}
const Parameter& MiniAcid::drumParameter(DrumAutomationParamId id) const {
  switch (id) {
    case DrumAutomationParamId::DrumEngine:
      return params[static_cast<int>(MiniAcidParamId::DrumEngine)];
    case DrumAutomationParamId::DrumVolume:
      return params[static_cast<int>(MiniAcidParamId::DrumVolume)];
    case DrumAutomationParamId::Distortion:
      return params[static_cast<int>(MiniAcidParamId::DrumDistortion)];
    case DrumAutomationParamId::Compression:
      return params[static_cast<int>(MiniAcidParamId::DrumCompression)];
    case DrumAutomationParamId::TransientAttack:
      return params[static_cast<int>(MiniAcidParamId::DrumTransientAttack)];
    case DrumAutomationParamId::TransientSustain:
      return params[static_cast<int>(MiniAcidParamId::DrumTransientSustain)];
    case DrumAutomationParamId::ReverbMix:
      return params[static_cast<int>(MiniAcidParamId::DrumReverbMix)];
    case DrumAutomationParamId::ReverbDecay:
      return params[static_cast<int>(MiniAcidParamId::DrumReverbDecay)];
    default:
      return params[static_cast<int>(MiniAcidParamId::DrumEngine)];
  }
}
const AutomationLane* MiniAcid::automationLane303(TB303ParamId id, int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  return activeSynthPattern(idx).automationLane(id);
}
AutomationLane* MiniAcid::editAutomationLane303(TB303ParamId id, int voiceIndex) {
  int idx = clamp303Voice(voiceIndex);
  return editSynthPattern(idx).editAutomationLane(id);
}
void MiniAcid::clearAutomationLane303(TB303ParamId id, int voiceIndex) {
  int idx = clamp303Voice(voiceIndex);
  editSynthPattern(idx).clearAutomationLane(id);
}
void MiniAcid::setAutomationLaneEnabled303(TB303ParamId id, bool enabled, int voiceIndex) {
  int idx = clamp303Voice(voiceIndex);
  AutomationLane* lane = editSynthPattern(idx).editAutomationLane(id);
  if (!lane) return;
  lane->enabled = enabled;
}
bool MiniAcid::toggleAutomationLaneEnabled303(TB303ParamId id, int voiceIndex) {
  const AutomationLane* lane = automationLane303(id, voiceIndex);
  bool next_enabled = lane ? !lane->enabled : true;
  setAutomationLaneEnabled303(id, next_enabled, voiceIndex);
  return true;
}
void MiniAcid::copy303AutomationToPattern(SynthPattern& dst, int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  const SynthPattern& src = activeSynthPattern(idx);
  for (int p = 0; p < static_cast<int>(TB303ParamId::Count); ++p) {
    copyAutomationLane(&src.automation[p], dst.automation[p]);
  }
}
void MiniAcid::paste303AutomationFromPattern(const SynthPattern& src, int voiceIndex) {
  int idx = clamp303Voice(voiceIndex);
  SynthPattern& dst = editSynthPattern(idx);
  for (int p = 0; p < static_cast<int>(TB303ParamId::Count); ++p) {
    copyAutomationLane(&src.automation[p], dst.automation[p]);
  }
}
const AutomationLane* MiniAcid::automationLaneDrum(DrumAutomationParamId id) const {
  return activeDrumPatternSet().automationLane(id);
}
AutomationLane* MiniAcid::editAutomationLaneDrum(DrumAutomationParamId id) {
  return editActiveDrumPatternSet().editAutomationLane(id);
}
void MiniAcid::clearAutomationLaneDrum(DrumAutomationParamId id) {
  editActiveDrumPatternSet().clearAutomationLane(id);
}
void MiniAcid::setAutomationLaneEnabledDrum(DrumAutomationParamId id, bool enabled) {
  AutomationLane* lane = editActiveDrumPatternSet().editAutomationLane(id);
  if (!lane) return;
  lane->enabled = enabled;
}
bool MiniAcid::toggleAutomationLaneEnabledDrum(DrumAutomationParamId id) {
  const AutomationLane* lane = automationLaneDrum(id);
  bool next_enabled = lane ? !lane->enabled : true;
  setAutomationLaneEnabledDrum(id, next_enabled);
  return true;
}
const int8_t* MiniAcid::pattern303Steps(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  refreshSynthCaches(idx);
  return synthNotesCache_[idx];
}
const bool* MiniAcid::pattern303AccentSteps(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  refreshSynthCaches(idx);
  return synthAccentCache_[idx];
}
const bool* MiniAcid::pattern303SlideSteps(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  refreshSynthCaches(idx);
  return synthSlideCache_[idx];
}
const bool* MiniAcid::patternKickSteps() const {
  refreshDrumCache(kDrumKickVoice);
  return drumHitCache_[kDrumKickVoice];
}
const bool* MiniAcid::patternSnareSteps() const {
  refreshDrumCache(kDrumSnareVoice);
  return drumHitCache_[kDrumSnareVoice];
}
const bool* MiniAcid::patternHatSteps() const {
  refreshDrumCache(kDrumHatVoice);
  return drumHitCache_[kDrumHatVoice];
}
const bool* MiniAcid::patternOpenHatSteps() const {
  refreshDrumCache(kDrumOpenHatVoice);
  return drumHitCache_[kDrumOpenHatVoice];
}
const bool* MiniAcid::patternMidTomSteps() const {
  refreshDrumCache(kDrumMidTomVoice);
  return drumHitCache_[kDrumMidTomVoice];
}
const bool* MiniAcid::patternHighTomSteps() const {
  refreshDrumCache(kDrumHighTomVoice);
  return drumHitCache_[kDrumHighTomVoice];
}
const bool* MiniAcid::patternRimSteps() const {
  refreshDrumCache(kDrumRimVoice);
  return drumHitCache_[kDrumRimVoice];
}
const bool* MiniAcid::patternClapSteps() const {
  refreshDrumCache(kDrumClapVoice);
  return drumHitCache_[kDrumClapVoice];
}
const bool* MiniAcid::patternDrumAccentSteps() const {
  int pat = songPatternIndexForTrack(SongTrack::Drums);
  const DrumPatternSet& set = pat >= 0 ? sceneManager_.getDrumPatternSet(pat)
                                       : kEmptyDrumPatternSet;
  return set.accents;
}
const bool* MiniAcid::patternKickAccentSteps() const {
  return patternDrumAccentSteps();
}
const bool* MiniAcid::patternSnareAccentSteps() const {
  return patternDrumAccentSteps();
}
const bool* MiniAcid::patternHatAccentSteps() const {
  return patternDrumAccentSteps();
}
const bool* MiniAcid::patternOpenHatAccentSteps() const {
  return patternDrumAccentSteps();
}
const bool* MiniAcid::patternMidTomAccentSteps() const {
  return patternDrumAccentSteps();
}
const bool* MiniAcid::patternHighTomAccentSteps() const {
  return patternDrumAccentSteps();
}
const bool* MiniAcid::patternRimAccentSteps() const {
  return patternDrumAccentSteps();
}
const bool* MiniAcid::patternClapAccentSteps() const {
  return patternDrumAccentSteps();
}

bool MiniAcid::songModeEnabled() const { return songMode_; }

void MiniAcid::setSongMode(bool enabled) {
  if (enabled == songMode_) return;
  if (enabled) {
    patternModeDrumPatternIndex_ = sceneManager_.getCurrentDrumPatternIndex();
    patternModeSynthPatternIndex_[0] = sceneManager_.getCurrentSynthPatternIndex(0);
    patternModeSynthPatternIndex_[1] = sceneManager_.getCurrentSynthPatternIndex(1);
    patternModeDrumBankIndex_ = sceneManager_.getCurrentBankIndex(0);
    patternModeSynthBankIndex_[0] = sceneManager_.getCurrentBankIndex(1);
    patternModeSynthBankIndex_[1] = sceneManager_.getCurrentBankIndex(2);
    songPlayheadPosition_ = clampSongPosition(sceneManager_.getSongPosition());
    sceneManager_.setSongPosition(songPlayheadPosition_);
    applySongPositionSelection();
  } else {
    sceneManager_.setCurrentDrumPatternIndex(patternModeDrumPatternIndex_);
    sceneManager_.setCurrentSynthPatternIndex(0, patternModeSynthPatternIndex_[0]);
    sceneManager_.setCurrentSynthPatternIndex(1, patternModeSynthPatternIndex_[1]);
    sceneManager_.setCurrentBankIndex(0, patternModeDrumBankIndex_);
    sceneManager_.setCurrentBankIndex(1, patternModeSynthBankIndex_[0]);
    sceneManager_.setCurrentBankIndex(2, patternModeSynthBankIndex_[1]);
  }
  songMode_ = enabled;
  sceneManager_.setSongMode(songMode_);
}

void MiniAcid::toggleSongMode() { setSongMode(!songMode_); }

bool MiniAcid::loopModeEnabled() const { return sceneManager_.loopMode(); }

void MiniAcid::setLoopMode(bool enabled) { sceneManager_.setLoopMode(enabled); }

void MiniAcid::setLoopRange(int startRow, int endRow) {
  sceneManager_.setLoopRange(startRow, endRow);
}

int MiniAcid::loopStartRow() const { return sceneManager_.loopStartRow(); }

int MiniAcid::loopEndRow() const { return sceneManager_.loopEndRow(); }

int MiniAcid::songLength() const { return sceneManager_.songLength(); }

int MiniAcid::currentSongPosition() const { return sceneManager_.getSongPosition(); }

int MiniAcid::songPlayheadPosition() const { return songPlayheadPosition_; }

void MiniAcid::setSongPosition(int position) {
  int pos = clampSongPosition(position);
  sceneManager_.setSongPosition(pos);
  if (!playing) songPlayheadPosition_ = pos;
  if (songMode_) applySongPositionSelection();
}

void MiniAcid::setSongPattern(int position, SongTrack track, int patternIndex) {
  sceneManager_.setSongPattern(position, track, patternIndex);
  if (songMode_ && position == currentSongPosition()) {
    applySongPositionSelection();
  }
}

void MiniAcid::clearSongPattern(int position, SongTrack track) {
  sceneManager_.clearSongPattern(position, track);
  int pos = clampSongPosition(sceneManager_.getSongPosition());
  sceneManager_.setSongPosition(pos);
  if (songMode_ && position == pos) {
    applySongPositionSelection();
  }
}

int MiniAcid::songPatternAt(int position, SongTrack track) const {
  return sceneManager_.songPattern(position, track);
}

const Song& MiniAcid::song() const { return sceneManager_.song(); }

int MiniAcid::display303PatternIndex(int voiceIndex) const {
  int idx = clamp303Voice(voiceIndex);
  if (songMode_) {
    int combined = sceneManager_.songPattern(sceneManager_.getSongPosition(),
                                             idx == 0 ? SongTrack::SynthA : SongTrack::SynthB);
    if (combined < 0) return -1;
    return songPatternIndexInBank(combined);
  }
  return sceneManager_.getCurrentSynthPatternIndex(idx);
}

int MiniAcid::displayDrumPatternIndex() const {
  if (songMode_) {
    int combined = sceneManager_.songPattern(sceneManager_.getSongPosition(), SongTrack::Drums);
    if (combined < 0) return -1;
    return songPatternIndexInBank(combined);
  }
  return sceneManager_.getCurrentDrumPatternIndex();
}

std::vector<std::string> MiniAcid::getAvailableDrumEngines() const {
  return {kDrumEngineOptions, kDrumEngineOptions + kDrumEngineOptionCount};
}

void MiniAcid::setDrumEngine(const std::string& engineName) {
  const std::string name = toLowerCopy(engineName);
  if (name == "9w9") selectDrumEngine(7);
  else if (name == "8w8") selectDrumEngine(6);
  else if (name == "6w6") selectDrumEngine(5);
  else if (name == "cr-78") selectDrumEngine(4);
  else if (name == "808 early") selectDrumEngine(3);
  else if (name.find("909") != std::string::npos) selectDrumEngine(1);
  else if (name.find("606") != std::string::npos) selectDrumEngine(2);
  else if (name.find("808") != std::string::npos) selectDrumEngine(0);
  baseKitIndex_ = drumKitIndex();
}

void MiniAcid::selectDrumEngine(int index) {
  if (index < 0 || index >= kDrumEngineOptionCount) return;
  if (static_cast<int>(drum_engine_type_) != index) {
    createDrumEngine(static_cast<DrumEngineType>(index));
    drumEngineName_ = kDrumEngineOptions[index];
  }
  params[static_cast<int>(MiniAcidParamId::DrumEngine)].setValue(static_cast<float>(index));
}

namespace {
float kitControlValue(const EngineParameter& descriptor, float value) {
  auto control = descriptor.control;
  control.setValue(value);
  return descriptor.engine >= 5 ? std::round(control.value()) : control.value();
}
}

void MiniAcid::setKitParameter(int handle, float value) {
  if (handle < 0 || handle >= static_cast<int>(kitBase_.size()) || !std::isfinite(value)) return;
  const auto& descriptor = kitParameters()[handle];
  value = kitControlValue(descriptor, value);
  sceneManager_.currentScene().kitBase[descriptor.key] = value;
  kitBase_[handle] = value;
  kitBaseAuthored_[handle] = true;
  applyKitValue(handle, value);
}

void MiniAcid::applyKitValue(int handle, float value, bool factory) {
  const auto& descriptor = kitParameters()[handle];
  const int engine = drumKitIndex();
  if (descriptor.engine != engine ||
      (kitLive_[handle] == value && kitAtFactory_[handle] == factory)) return;
  bool applied = true;
  if (engine == 5) {
    applied = schwung606_.setKitParameter(descriptor.nativeHandle, static_cast<int>(value));
  } else if (engine == 6) {
    applied = schwung808_.setKitParameter(descriptor.nativeHandle, static_cast<int>(value));
  } else if (engine == 7) {
    applied = schwung909_.setKitParameter(descriptor.nativeHandle, factory ? descriptor.rawDefault : value, factory);
  } else {
    drums->setParameter(DrumParamId::MainVolume, value);
    nativeKitGain_ = value / descriptor.control.value();
  }
  if (applied) {
    kitLive_[handle] = value;
    kitAtFactory_[handle] = factory;
  }
}

void MiniAcid::restoreKitBase() {
  const auto range = kitParameterRange(drumKitIndex());
  for (int handle = range.first; handle < range.last && handle < static_cast<int>(kitBase_.size()); ++handle) {
    applyKitValue(handle, kitBase_[handle], !kitBaseAuthored_[handle]);
  }
}

const AutomationLane* MiniAcid::kitAutomationLane(int handle) const {
  for (const auto& entry : activeDrumPatternSet().kitAutomation) {
    if (entry.handle == handle) return &entry.lane;
  }
  return nullptr;
}

AutomationLane* MiniAcid::editKitAutomationLane(int handle) {
  if (handle < 0 || handle >= static_cast<int>(kitParameters().size())) return nullptr;
  auto& entries = editActiveDrumPatternSet().kitAutomation;
  for (auto& entry : entries) {
    if (entry.handle == handle) return &entry.lane;
  }
  entries.push_back({kitParameters()[handle].key, {}, handle});
  return &entries.back().lane;
}

void MiniAcid::applyKitAutomation(float t) {
  const auto range = kitParameterRange(drumKitIndex());
  if (++kitTick_ == 0) {
    std::fill(kitAutomationTick_.begin(), kitAutomationTick_.end(), 0);
    ++kitTick_;
  }
  for (const auto& entry : activeDrumPatternSet().kitAutomation) {
    if (entry.handle < range.first || entry.handle >= range.last ||
        !entry.lane.enabled || !entry.lane.hasNodes()) continue;
    const auto& descriptor = kitParameters()[entry.handle];
    const auto& control = descriptor.control;
    const float y = entry.lane.evaluate(t);
    const float value = control.hasOptions() ? entry.lane.nativeOption(static_cast<int>(y))
        : control.min() + y * kAutomationValueScale * (control.max() - control.min());
    applyKitValue(entry.handle, kitControlValue(descriptor, value));
    kitAutomationTick_[entry.handle] = kitTick_;
  }
  for (int handle = range.first; handle < range.last; ++handle) {
    if (kitAutomationTick_[handle] != kitTick_)
      applyKitValue(handle, kitBase_[handle], !kitBaseAuthored_[handle]);
  }
}

void MiniAcid::setSynthControl(const EngineParameter& descriptor, float value, int voice) {
  set303Parameter(static_cast<TB303ParamId>(descriptor.nativeHandle), value, voice);
}

void MiniAcid::destroyDrumEngine() {
  if (!drums) return;
  switch (drum_engine_type_) {
    case DrumEngineType::SW909:
      schwung909_.reset();
      break;
    case DrumEngineType::SW808:
      schwung808_.reset();
      break;
    case DrumEngineType::SW606:
      schwung606_.reset();
      break;
    case DrumEngineType::Early808:
      static_cast<TR808DrumSynthVoice*>(drums)->~TR808DrumSynthVoice();
      break;
    case DrumEngineType::TR808:
      static_cast<OriginalTR808DrumSynthVoice*>(drums)->~OriginalTR808DrumSynthVoice();
      break;
    case DrumEngineType::TR909:
      reinterpret_cast<TR909DrumSynthVoice*>(drums)->~TR909DrumSynthVoice();
      break;
    case DrumEngineType::CR78:
      static_cast<CR78DrumSynthVoice*>(drums)->~CR78DrumSynthVoice();
      break;
    case DrumEngineType::TR606:
      static_cast<OriginalTR606DrumSynthVoice*>(drums)->~OriginalTR606DrumSynthVoice();
      break;
  }
  drums = nullptr;
}

void MiniAcid::createDrumEngine(DrumEngineType type) {
  if (drums && drum_engine_type_ == type) return;
  drumSwitchOffset_ = needsAudio() ? lastDrumMix_ : 0.f;
  drumSwitchDecay_ = expf(-1.f / (sampleRateValue * .0015f));
  destroyDrumEngine();
  drum_engine_type_ = type;
  switch (type) {
    case DrumEngineType::SW909:
      schwung909_.reset();
      drums = &schwung909_;
      break;
    case DrumEngineType::SW808:
      schwung808_.reset();
      drums = &schwung808_;
      break;
    case DrumEngineType::SW606:
      schwung606_.reset();
      drums = &schwung606_;
      break;
    case DrumEngineType::Early808:
      drums = new (&drum_storage_) TR808DrumSynthVoice(sampleRateValue, TR808DrumSynthVoice::Clap::Early);
      break;
    case DrumEngineType::TR808:
      drums = new (&drum_storage_) OriginalTR808DrumSynthVoice(sampleRateValue);
      break;
    case DrumEngineType::TR909:
      drums = new (&drum_storage_) TR909DrumSynthVoice(sampleRateValue);
      break;
    case DrumEngineType::CR78:
      drums = new (&drum_storage_) CR78DrumSynthVoice(sampleRateValue);
      break;
    case DrumEngineType::TR606:
      drums = new (&drum_storage_) OriginalTR606DrumSynthVoice(sampleRateValue);
      break;
  }
  nativeKitGain_ = 1.f;
  if (!kitBase_.empty()) {
    if (drumKitIndex() < 5) {
      const int volume = kitParameterRange(drumKitIndex()).first;
      kitLive_[volume] = kitParameters()[volume].control.value();
    }
    restoreKitBase();
  }

}

std::string MiniAcid::currentDrumEngineName() const {
  return drumEngineName_;
}

size_t MiniAcid::copyLastAudio(int16_t *dst, size_t maxSamples) const {
  if (!dst || maxSamples == 0) return 0;
  size_t n = lastBufferCount;
  if (n > maxSamples) n = maxSamples;
  for (size_t i = 0; i < n; ++i) dst[i] = lastBuffer[i];
  return n;
}

void MiniAcid::toggleMute303(int voiceIndex) {
  int idx = clamp303Voice(voiceIndex);
  if (idx == 0)
    mute303 = !mute303;
  else
    mute303_2 = !mute303_2;
}
void MiniAcid::toggleMuteKick() { muteKick = !muteKick; }
void MiniAcid::toggleMuteSnare() { muteSnare = !muteSnare; }
void MiniAcid::toggleMuteHat() { muteHat = !muteHat; }
void MiniAcid::toggleMuteOpenHat() { muteOpenHat = !muteOpenHat; }
void MiniAcid::toggleMuteMidTom() { muteMidTom = !muteMidTom; }
void MiniAcid::toggleMuteHighTom() { muteHighTom = !muteHighTom; }
void MiniAcid::toggleMuteRim() { muteRim = !muteRim; }
void MiniAcid::toggleMuteClap() { muteClap = !muteClap; }
void MiniAcid::toggleDelay303(int voiceIndex) {
  setSynthControl(synthParameterDescriptor(TB303ParamId::Delay),
                  1.f - synthParameterBase(TB303ParamId::Delay, voiceIndex), voiceIndex);
}

void MiniAcid::toggleDistortion303(int voiceIndex) {
  setSynthControl(synthParameterDescriptor(TB303ParamId::Distortion),
                  1.f - synthParameterBase(TB303ParamId::Distortion, voiceIndex), voiceIndex);
}

void MiniAcid::setDrumPatternIndex(int patternIndex) {
  sceneManager_.setCurrentDrumPatternIndex(patternIndex);
}

void MiniAcid::shiftDrumPatternIndex(int delta) {
  int current = sceneManager_.getCurrentDrumPatternIndex();
  int next = current + delta;
  if (next < 0) next = Bank<DrumPatternSet>::kPatterns - 1;
  if (next >= Bank<DrumPatternSet>::kPatterns) next = 0;
  sceneManager_.setCurrentDrumPatternIndex(next);
}

void MiniAcid::setDrumBankIndex(int bankIndex) {
  sceneManager_.setCurrentBankIndex(0, bankIndex);
}

void MiniAcid::adjust303Parameter(TB303ParamId id, int steps, int voiceIndex) {
  auto control = parameter303(id, voiceIndex);
  const float base = synthParameterBase(id, voiceIndex);
  set303Parameter(id, base + control.step() * steps, voiceIndex);
}

void MiniAcid::set303Parameter(TB303ParamId id, float value, int voiceIndex) {
  auto control = parameter303(id, voiceIndex);
  if (!std::isfinite(value)) return;
  control.setValue(value);
  synthBase_[clamp303Voice(voiceIndex)][static_cast<int>(id)] = control.value();
  apply303Parameter(id, control.value(), voiceIndex);
}

void MiniAcid::apply303Parameter(TB303ParamId id, float value, int voiceIndex) {
  const bool first = clamp303Voice(voiceIndex) == 0;
  auto& voice = first ? voice303 : voice3032;
  if (voice.parameterValue(id) == value) return;
  voice.setParameter(id, value);
  const bool enabled = value >= .5f;
  if (id == TB303ParamId::Delay) {
    (first ? delay303Enabled : delay3032Enabled) = enabled;
    (first ? delay303 : delay3032).setEnabled(enabled);
  } else if (id == TB303ParamId::Distortion) {
    (first ? distortion303Enabled : distortion3032Enabled) = enabled;
    (first ? distortion303 : distortion3032).setEnabled(enabled);
  }
}
void MiniAcid::set303PatternIndex(int voiceIndex, int patternIndex) {
  int idx = clamp303Voice(voiceIndex);
  sceneManager_.setCurrentSynthPatternIndex(idx, patternIndex);
}
void MiniAcid::shift303PatternIndex(int voiceIndex, int delta) {
  int idx = clamp303Voice(voiceIndex);
  int current = sceneManager_.getCurrentSynthPatternIndex(idx);
  int next = current + delta;
  if (next < 0) next = Bank<SynthPattern>::kPatterns - 1;
  if (next >= Bank<SynthPattern>::kPatterns) next = 0;
  sceneManager_.setCurrentSynthPatternIndex(idx, next);
}

void MiniAcid::set303BankIndex(int voiceIndex, int bankIndex) {
  int idx = clamp303Voice(voiceIndex);
  sceneManager_.setCurrentBankIndex(idx + 1, bankIndex);
}
namespace {
template <typename Step, size_t Count>
void transformTime(Step (&steps)[Count], PatternEdit edit) {
  switch (edit) {
    case PatternEdit::Right:
      std::rotate(steps, steps + Count - 1, steps + Count);
      break;
    case PatternEdit::Left:
      std::rotate(steps, steps + 1, steps + Count);
      break;
    case PatternEdit::RepeatHalf:
      static_assert(Count % 2 == 0);
      std::copy_n(steps, Count / 2, steps + Count / 2);
      break;
    default:
      break;
  }
}
}

void MiniAcid::transform303Pattern(int voiceIndex, PatternEdit edit) {
  const auto voice = clamp303Voice(voiceIndex);
  if (display303PatternIndex(voice) < 0) return;
  auto& steps = editSynthPattern(voice).steps;
  if (edit == PatternEdit::Up || edit == PatternEdit::Down) {
    const int delta = edit == PatternEdit::Up ? 1 : -1;
    for (auto& step : steps) {
      if (step.note < 0) continue;
      const int note = step.note + delta;
      step.note = note < kMin303Note ? -1 : clamp303Note(note);
    }
    return;
  }
  transformTime(steps, edit);
}

void MiniAcid::transformDrumPattern(PatternEdit edit) {
  if (displayDrumPatternIndex() < 0) return;
  auto& pattern = sceneManager_.editCurrentDrumPattern();
  if (edit == PatternEdit::Up || edit == PatternEdit::Down) {
    auto& rows = pattern.voices;
    std::rotate(rows, rows + (edit == PatternEdit::Up ? 1 : DrumPatternSet::kVoices - 1),
                rows + DrumPatternSet::kVoices);
    return;
  }
  for (auto& row : pattern.voices) transformTime(row.steps, edit);
  transformTime(pattern.accents, edit);
}

void MiniAcid::adjust303StepNote(int voiceIndex, int stepIndex, int semitoneDelta) {
  int idx = clamp303Voice(voiceIndex);
  int step = clamp303Step(stepIndex);
  SynthPattern& pattern = editSynthPattern(idx);
  int note = pattern.steps[step].note;
  if (note < 0) {
    if (semitoneDelta <= 0) return; // keep rests when moving downward
    note = kMin303Note;
  }
  note += semitoneDelta;
  if (note < kMin303Note) {
    pattern.steps[step].note = -1;
    return;
  }
  note = clamp303Note(note);
  pattern.steps[step].note = static_cast<int8_t>(note);
}
void MiniAcid::adjust303StepOctave(int voiceIndex, int stepIndex, int octaveDelta) {
  adjust303StepNote(voiceIndex, stepIndex, octaveDelta * 12);
}
void MiniAcid::clear303StepNote(int voiceIndex, int stepIndex) {
  int idx = clamp303Voice(voiceIndex);
  int step = clamp303Step(stepIndex);
  SynthPattern& pattern = editSynthPattern(idx);
  pattern.steps[step].note = -1;
}
void MiniAcid::toggle303AccentStep(int voiceIndex, int stepIndex) {
  int idx = clamp303Voice(voiceIndex);
  int step = clamp303Step(stepIndex);
  SynthPattern& pattern = editSynthPattern(idx);
  pattern.steps[step].accent = !pattern.steps[step].accent;
}
void MiniAcid::toggle303SlideStep(int voiceIndex, int stepIndex) {
  int idx = clamp303Voice(voiceIndex);
  int step = clamp303Step(stepIndex);
  SynthPattern& pattern = editSynthPattern(idx);
  pattern.steps[step].slide = !pattern.steps[step].slide;
}

void MiniAcid::toggleDrumStep(int voiceIndex, int stepIndex) {
  int voice = clampDrumVoice(voiceIndex);
  int step = stepIndex;
  if (step < 0) step = 0;
  if (step >= DrumPattern::kSteps) step = DrumPattern::kSteps - 1;
  DrumPattern& pattern = editDrumPattern(voice);
  pattern.steps[step].hit = !pattern.steps[step].hit;
}

void MiniAcid::toggleDrumAccentStep(int stepIndex) {
  int step = stepIndex;
  if (step < 0) step = 0;
  if (step >= DrumPattern::kSteps) step = DrumPattern::kSteps - 1;
  DrumPatternSet& patternSet = sceneManager_.editCurrentDrumPattern();
  patternSet.accents[step] = !patternSet.accents[step];
}

void MiniAcid::setDrumAccentStep(int stepIndex, bool accent) {
  int step = stepIndex;
  if (step < 0) step = 0;
  if (step >= DrumPattern::kSteps) step = DrumPattern::kSteps - 1;
  DrumPatternSet& patternSet = sceneManager_.editCurrentDrumPattern();
  patternSet.accents[step] = accent;
}

int MiniAcid::clamp303Voice(int voiceIndex) const {
  if (voiceIndex < 0) return 0;
  if (voiceIndex >= NUM_303_VOICES) return NUM_303_VOICES - 1;
  return voiceIndex;
}
int MiniAcid::clampDrumVoice(int voiceIndex) const {
  if (voiceIndex < 0) return 0;
  if (voiceIndex >= NUM_DRUM_VOICES) return NUM_DRUM_VOICES - 1;
  return voiceIndex;
}
int MiniAcid::clamp303Step(int stepIndex) const {
  if (stepIndex < 0) return 0;
  if (stepIndex >= SEQ_STEPS) return SEQ_STEPS - 1;
  return stepIndex;
}
int MiniAcid::clamp303Note(int note) const {
  if (note < kMin303Note) return kMin303Note;
  if (note > kMax303Note) return kMax303Note;
  return note;
}

const SynthPattern& MiniAcid::synthPattern(int synthIndex) const {
  int idx = clamp303Voice(synthIndex);
  return sceneManager_.getCurrentSynthPattern(idx);
}

SynthPattern& MiniAcid::editSynthPattern(int synthIndex) {
  int idx = clamp303Voice(synthIndex);
  return sceneManager_.editCurrentSynthPattern(idx);
}

const DrumPattern& MiniAcid::drumPattern(int drumVoiceIndex) const {
  int idx = clampDrumVoice(drumVoiceIndex);
  const DrumPatternSet& patternSet = sceneManager_.getCurrentDrumPattern();
  return patternSet.voices[idx];
}

DrumPattern& MiniAcid::editDrumPattern(int drumVoiceIndex) {
  int idx = clampDrumVoice(drumVoiceIndex);
  DrumPatternSet& patternSet = sceneManager_.editCurrentDrumPattern();
  return patternSet.voices[idx];
}

const DrumPatternSet& MiniAcid::activeDrumPatternSet() const {
  int pat = songPatternIndexForTrack(SongTrack::Drums);
  if (pat < 0) return kEmptyDrumPatternSet;
  return sceneManager_.getDrumPatternSet(pat);
}

DrumPatternSet& MiniAcid::editActiveDrumPatternSet() {
  return sceneManager_.editCurrentDrumPattern();
}

int MiniAcid::songPatternIndexForTrack(SongTrack track) const {
  if (!songMode_) {
    switch (track) {
    case SongTrack::SynthA:
      return sceneManager_.getCurrentSynthPatternIndex(0);
    case SongTrack::SynthB:
      return sceneManager_.getCurrentSynthPatternIndex(1);
    case SongTrack::Drums:
      return sceneManager_.getCurrentDrumPatternIndex();
    default:
      return -1;
    }
  }
  int pos = clampSongPosition(sceneManager_.getSongPosition());
  int combined = sceneManager_.songPattern(pos, track);
  if (combined < 0) return -1;
  return songPatternIndexInBank(combined);
}

const SynthPattern& MiniAcid::activeSynthPattern(int synthIndex) const {
  int idx = clamp303Voice(synthIndex);
  SongTrack track = idx == 0 ? SongTrack::SynthA : SongTrack::SynthB;
  int pat = songPatternIndexForTrack(track);
  if (pat < 0) return kEmptySynthPattern;
  return sceneManager_.getSynthPattern(idx, pat);
}

const DrumPattern& MiniAcid::activeDrumPattern(int drumVoiceIndex) const {
  int idx = clampDrumVoice(drumVoiceIndex);
  int pat = songPatternIndexForTrack(SongTrack::Drums);
  const DrumPatternSet& set = pat >= 0 ? sceneManager_.getDrumPatternSet(pat)
                                       : kEmptyDrumPatternSet;
  return set.voices[idx];
}

int MiniAcid::clampSongPosition(int position) const {
  int len = sceneManager_.songLength();
  if (len < 1) len = 1;
  if (position < 0) return 0;
  if (position >= len) return len - 1;
  if (position >= Song::kMaxPositions) return Song::kMaxPositions - 1;
  return position;
}

void MiniAcid::applySongPositionSelection() {
  if (!songMode_) return;
  int pos = clampSongPosition(sceneManager_.getSongPosition());
  sceneManager_.setSongPosition(pos);
  songPlayheadPosition_ = pos;
  int patA = sceneManager_.songPattern(pos, SongTrack::SynthA);
  int patB = sceneManager_.songPattern(pos, SongTrack::SynthB);
  int patD = sceneManager_.songPattern(pos, SongTrack::Drums);

  if (patA < 0) {
    sceneManager_.setCurrentBankIndex(1, patternModeSynthBankIndex_[0]);
    sceneManager_.setCurrentSynthPatternIndex(0, patternModeSynthPatternIndex_[0]);
  } else {
    int bank = songPatternBank(patA);
    int pat = songPatternIndexInBank(patA);
    if (bank < 0) bank = 0;
    if (bank >= kBankCount) bank = kBankCount - 1;
    sceneManager_.setCurrentBankIndex(1, bank);
    sceneManager_.setCurrentSynthPatternIndex(0, pat);
  }

  if (patB < 0) {
    sceneManager_.setCurrentBankIndex(2, patternModeSynthBankIndex_[1]);
    sceneManager_.setCurrentSynthPatternIndex(1, patternModeSynthPatternIndex_[1]);
  } else {
    int bank = songPatternBank(patB);
    int pat = songPatternIndexInBank(patB);
    if (bank < 0) bank = 0;
    if (bank >= kBankCount) bank = kBankCount - 1;
    sceneManager_.setCurrentBankIndex(2, bank);
    sceneManager_.setCurrentSynthPatternIndex(1, pat);
  }

  if (patD < 0) {
    sceneManager_.setCurrentBankIndex(0, patternModeDrumBankIndex_);
    sceneManager_.setCurrentDrumPatternIndex(patternModeDrumPatternIndex_);
  } else {
    int bank = songPatternBank(patD);
    int pat = songPatternIndexInBank(patD);
    if (bank < 0) bank = 0;
    if (bank >= kBankCount) bank = kBankCount - 1;
    sceneManager_.setCurrentBankIndex(0, bank);
    sceneManager_.setCurrentDrumPatternIndex(pat);
  }
}

void MiniAcid::advanceSongPlayhead() {
  int len = sceneManager_.songLength();
  if (len < 1) len = 1;
  int nextPos = (songPlayheadPosition_ + 1) % len;
  if (sceneManager_.loopMode()) {
    int loopStart = sceneManager_.loopStartRow();
    int loopEnd = sceneManager_.loopEndRow();
    if (loopStart < 0) loopStart = 0;
    if (loopEnd < 0) loopEnd = 0;
    if (loopStart >= len) loopStart = len - 1;
    if (loopEnd >= len) loopEnd = len - 1;
    if (loopStart > loopEnd) {
      int tmp = loopStart;
      loopStart = loopEnd;
      loopEnd = tmp;
    }
    if (songPlayheadPosition_ < loopStart || songPlayheadPosition_ > loopEnd) {
      nextPos = loopStart;
    } else if (songPlayheadPosition_ >= loopEnd) {
      nextPos = loopStart;
    } else {
      nextPos = songPlayheadPosition_ + 1;
    }
  }
  songPlayheadPosition_ = nextPos;
  sceneManager_.setSongPosition(songPlayheadPosition_);
  applySongPositionSelection();
}

void MiniAcid::refreshSynthCaches(int synthIndex) const {
  int idx = clamp303Voice(synthIndex);
  const SynthPattern& pattern = activeSynthPattern(idx);
  for (int i = 0; i < SEQ_STEPS; ++i) {
    synthNotesCache_[idx][i] = static_cast<int8_t>(pattern.steps[i].note);
    synthAccentCache_[idx][i] = pattern.steps[i].accent;
    synthSlideCache_[idx][i] = pattern.steps[i].slide;
  }
}

void MiniAcid::refreshDrumCache(int drumVoiceIndex) const {
  int idx = clampDrumVoice(drumVoiceIndex);
  const DrumPattern& pattern = activeDrumPattern(idx);
  for (int i = 0; i < SEQ_STEPS; ++i) {
    drumHitCache_[idx][i] = pattern.steps[i].hit;
  }
}

void MiniAcid::applySynthAutomation(int voiceIndex, float t) {
  int idx = clamp303Voice(voiceIndex);
  const SynthPattern& pattern = activeSynthPattern(idx);
  for (int p = 0; p < static_cast<int>(TB303ParamId::Count); ++p) {
    const AutomationLane& lane = pattern.automation[p];
    TB303ParamId paramId = static_cast<TB303ParamId>(p);
    if (!lane.enabled || lane.nodeCount == 0) {
      apply303Parameter(paramId, synthBase_[idx][p], idx);
      continue;
    }
    uint8_t value = lane.evaluate(t);
    const Parameter& param = parameter303(paramId, idx);
    float paramValue = 0.0f;
    if (param.hasOptions()) {
      int options = param.optionCount();
      if (options <= 1) {
        paramValue = 0.0f;
      } else if (lane.hasOptions()) {
        paramValue = static_cast<float>(lane.nativeOption(value));
      } else {
        float norm = static_cast<float>(value) * kAutomationValueScale;
        paramValue = norm * static_cast<float>(options - 1);
      }
    } else {
      float minVal = param.min();
      float maxVal = param.max();
      if (lane.hasOptions()) {
        int maxIndex = lane.optionCount > 1 ? lane.optionCount - 1 : 0;
        float laneNorm = maxIndex > 0
          ? static_cast<float>(lane.clampOptionIndex(static_cast<int>(value))) /
            static_cast<float>(maxIndex)
          : 0.0f;
        paramValue = minVal + laneNorm * (maxVal - minVal);
      } else {
        float norm = static_cast<float>(value) * kAutomationValueScale;
        paramValue = minVal + norm * (maxVal - minVal);
      }
    }
    apply303Parameter(paramId, paramValue, voiceIndex);
  }
}

namespace {
constexpr MiniAcidParamId kDrumTargets[] = {
    MiniAcidParamId::DrumEngine, MiniAcidParamId::DrumDistortion, MiniAcidParamId::DrumCompression,
    MiniAcidParamId::DrumTransientAttack, MiniAcidParamId::DrumTransientSustain,
    MiniAcidParamId::DrumReverbMix, MiniAcidParamId::DrumReverbDecay, MiniAcidParamId::DrumVolume
};
static_assert(std::size(kDrumTargets) == static_cast<int>(DrumAutomationParamId::Count));
}

void MiniAcid::applyDrumAutomation(float t) {
  const DrumPatternSet& patternSet = activeDrumPatternSet();
  const auto& kitLane = patternSet.automation[0];
#if !MINIACID_PERF_TEST_DISABLE_DRUM_ENGINE_AUTOMATION
  int kit = baseKitIndex_;
  if (kitLane.enabled && kitLane.hasNodes()) {
    const auto value = kitLane.evaluate(t);
    kit = kitLane.hasOptions() ? kitLane.nativeOption(value) : legacySoundOptionIndex(value);
  }
  selectDrumEngine(kit);
#endif
  for (size_t p = 1; p < std::size(kDrumTargets); ++p) {
    const auto& lane = patternSet.automation[p];
    const auto target = kDrumTargets[p];
    const auto& control = params[static_cast<int>(target)];
    const float value = lane.enabled && lane.hasNodes()
        ? control.min() + lane.evaluate(t) * kAutomationValueScale * (control.max() - control.min())
        : globalBase_[static_cast<int>(target)];
    if (control.value() != value) applyParameter(target, value);
  }
}

void MiniAcid::updateSamplesPerStep() {
  samplesPerStep = sampleRateValue * 60.0 / (bpmValue * 4.0);
}

float MiniAcid::noteToFreq(int note) {
  return 440.0f * powf(2.0f, (note - 69) / 12.0f);
}

void MiniAcid::advanceStep() {
  int prevStep = currentStepIndex;
  currentStepIndex = (currentStepIndex + 1) % SEQ_STEPS;

  if (songMode_) {
    if (prevStep < 0) {
      songPlayheadPosition_ = clampSongPosition(sceneManager_.getSongPosition());
      sceneManager_.setSongPosition(songPlayheadPosition_);
      applySongPositionSelection();
    } else if (currentStepIndex == 0) {
      advanceSongPlayhead();
    }
  }
#if !MINIACID_PERF_TEST_DISABLE_DRUM_AUTOMATION
  applyDrumAutomation(static_cast<float>(currentStepIndex));
  applyKitAutomation(static_cast<float>(currentStepIndex));
#endif

  // DEBUG: toggle drum kit every measure for testing
  /*
  if (prevStep >= 0 && currentStepIndex == 0) {
    drumCycleIndex_ = (drumCycleIndex_ + 1) % 3;
    if (drumCycleIndex_ == 0) {
      createDrumEngine(DrumEngineType::TR808);
      // printf("Switched to TR-808 drum kit\n");
    } else if (drumCycleIndex_ == 1) {
      createDrumEngine(DrumEngineType::TR909);
      // printf("Switched to TR-909 drum kit\n");
    } else {
      createDrumEngine(DrumEngineType::TR606);
      // printf("Switched to TR-606 drum kit\n");
    }
  }
  */
  int songPatternA = songPatternIndexForTrack(SongTrack::SynthA);
  int songPatternB = songPatternIndexForTrack(SongTrack::SynthB);
  int songPatternDrums = songPatternIndexForTrack(SongTrack::Drums);

  // 303 voices
  const SynthPattern& synthA = activeSynthPattern(0);
  const SynthPattern& synthB = activeSynthPattern(1);
  const SynthStep& stepA = synthA.steps[currentStepIndex];
  const SynthStep& stepB = synthB.steps[currentStepIndex];
  int note = stepA.note;
  bool accent = stepA.accent;
  bool slide = stepA.slide;

  int note2 = stepB.note;
  bool accent2 = stepB.accent;
  bool slide2 = stepB.slide;

  if (!externalHeld_[0]) {
    if (!mute303 && songPatternA >= 0 && note >= 0) voice303.startNote(noteToFreq(note), accent, slide);
    else voice303.release();
  }

  if (!externalHeld_[1]) {
    if (!mute303_2 && songPatternB >= 0 && note2 >= 0) voice3032.startNote(noteToFreq(note2), accent2, slide2);
    else voice3032.release();
  }

  // Drums
  const DrumPattern& kick = activeDrumPattern(kDrumKickVoice);
  const DrumPattern& snare = activeDrumPattern(kDrumSnareVoice);
  const DrumPattern& hat = activeDrumPattern(kDrumHatVoice);
  const DrumPattern& openHat = activeDrumPattern(kDrumOpenHatVoice);
  const DrumPattern& midTom = activeDrumPattern(kDrumMidTomVoice);
  const DrumPattern& highTom = activeDrumPattern(kDrumHighTomVoice);
  const DrumPattern& rim = activeDrumPattern(kDrumRimVoice);
  const DrumPattern& clap = activeDrumPattern(kDrumClapVoice);

  bool drumsActive = songPatternDrums >= 0;
  const DrumPatternSet& patternSet = activeDrumPatternSet();
  bool stepAccent = patternSet.accents[currentStepIndex];

  if (stepObserver_) {
    auto a = stepA;
    auto b = stepB;
    if (mute303 || songPatternA < 0 || externalHeld_[0]) a.note = -1;
    if (mute303_2 || songPatternB < 0 || externalHeld_[1]) b.note = -1;
    const SynthStep steps[] = {a,b};
    const bool muted[] = {muteKick, muteSnare, muteHat, muteOpenHat,
                          muteMidTom, muteHighTom, muteRim, muteClap};
    const DrumPattern* rows[] = {&kick,&snare,&hat,&openHat,&midTom,&highTom,&rim,&clap};
    uint8_t mask = 0;
    if (drumsActive) for (int lane = 0; lane < NUM_DRUM_VOICES; ++lane)
      if (!muted[lane] && rows[lane]->steps[currentStepIndex].hit) mask |= 1u << lane;
    stepObserver_(stepContext_, renderedFrame_, steps, mask, stepAccent);
  }

  if (kick.steps[currentStepIndex].hit && !muteKick && drumsActive)
    drums->triggerKick(stepAccent);
  if (snare.steps[currentStepIndex].hit && !muteSnare && drumsActive)
    drums->triggerSnare(stepAccent);
  if (hat.steps[currentStepIndex].hit && !muteHat && drumsActive)
    drums->triggerHat(stepAccent);
  if (openHat.steps[currentStepIndex].hit && !muteOpenHat && drumsActive)
    drums->triggerOpenHat(stepAccent);
  if (midTom.steps[currentStepIndex].hit && !muteMidTom && drumsActive)
    drums->triggerMidTom(stepAccent);
  if (highTom.steps[currentStepIndex].hit && !muteHighTom && drumsActive)
    drums->triggerHighTom(stepAccent);
  if (rim.steps[currentStepIndex].hit && !muteRim && drumsActive)
    drums->triggerRim(stepAccent);
  if (clap.steps[currentStepIndex].hit && !muteClap && drumsActive)
    //drums->triggerCymbal(stepAccent);
    drums->triggerClap(stepAccent);
}

void MiniAcid::setExternal303Note(int voice, int note, bool accent, bool immediate) {
  auto& synth = voice == 0 ? voice303 : voice3032;
  const bool hadNote = externalHeld_[voice];
  externalHeld_[voice] = note >= 0;
  // Releasing an idle external voice must not truncate a sequencer note.
  if (note >= 0) synth.startNote(noteToFreq(note), accent, false);
  else if (hadNote && immediate) synth.silence();
  else if (hadNote) synth.release();
}

void MiniAcid::triggerExternalDrum(int lane, bool accent) {
  externalDrums_ = true;
  switch (lane) {
    case 0: drums->triggerKick(accent); break;
    case 1: drums->triggerSnare(accent); break;
    case 2: drums->triggerHat(accent); break;
    case 3: drums->triggerOpenHat(accent); break;
    case 4: drums->triggerMidTom(accent); break;
    case 5: drums->triggerHighTom(accent); break;
    case 6: drums->triggerRim(accent); break;
    case 7: drums->triggerClap(accent); break;
  }
}

void MiniAcid::triggerExternalDrumVelocity(int lane, int velocity) {
  if (lane < 0 || lane >= NUM_DRUM_VOICES || velocity <= 0) return;
  externalDrums_ = true;
  drums->triggerVelocity(lane, velocity);
}

void MiniAcid::releaseExternalDrums() {
  if (externalDrums_) drums->reset();
  externalDrums_ = false;
}

void MiniAcid::generateAudioBuffer(int16_t *buffer, size_t numSamples) {
  if (!buffer || numSamples == 0) {
    return;
  }

  updateSamplesPerStep();
  delay303.setBpm(bpmValue);
  delay3032.setBpm(bpmValue);

  for (size_t i = 0; i < numSamples; ++i, ++renderedFrame_) {
    if (playing) {
      if (samplesIntoStep >= samplesPerStep) {
        samplesIntoStep -= samplesPerStep;
        advanceStep();
      }
      samplesIntoStep++;

      int step = currentStepIndex;
      if (step < 0) step = 0;
      float frac = samplesPerStep > 0.0f ? static_cast<float>(samplesIntoStep) / samplesPerStep : 0.0f;
      float t = static_cast<float>(step) + frac;
#if !MINIACID_DISABLE_AUTOMATION_APPLY
      if (automationSampleCountdown_ == 0) {
        automationSampleCountdown_ = automationSampleStride_ - 1;
        applySynthAutomation(0, t);
        applySynthAutomation(1, t);
        applyKitAutomation(t);
      } else {
        --automationSampleCountdown_;
      }
#endif
    }

    float sample = 0.0f;
    float drumSample = 0.0f;
    if (needsAudio()) {
      float sample303 = 0.0f;
      if (!mute303) {
        float v = voice303.process() * 0.5f;
        v = distortion303.process(v);
        sample303 += delay303.process(v);
      } else {
        // keep delay line ticking even while muted to let tails decay
        delay303.process(0.0f);
      }
      if (!mute303_2) {
        float v = voice3032.process() * 0.5f;
        v = distortion3032.process(v);
        sample303 += delay3032.process(v);
      } else {
        delay3032.process(0.0f);
      }
      const bool drumMutes[] = {muteKick, muteSnare, muteHat, muteOpenHat, muteMidTom,
                                muteHighTom, muteRim, muteClap};
      drumSample = drums->renderFrame(drumMutes) * nativeKitGain_;
      drumSample += drumSwitchOffset_;
      lastDrumMix_ = drumSample;
      drumSwitchOffset_ = fabsf(drumSwitchOffset_) > .00001f
                        ? drumSwitchOffset_ * drumSwitchDecay_ : 0.f;
#if !MINIACID_PERF_TEST_DISABLE_DRUM_FX
      drumSample = drumTransientShaper.process(drumSample);
      drumSample = drumDistortion.process(drumSample);
      drumSample = drumCompressor.process(drumSample);
      drumSample = drumReverb.process(drumSample);
#endif
      float drumVolume = params[static_cast<int>(MiniAcidParamId::DrumVolume)].value();
      drumSample *= drumVolume;
      // Keep stacked transients within the drum bus headroom. Leave single hits
      // below the knee untouched and keep the synth gain independent.
      const float excess = fabsf(drumSample) - .87f;
      if (excess > 0.f && drum_engine_type_ != DrumEngineType::TR808
          && drum_engine_type_ != DrumEngineType::TR606) {
        const float limited = .87f + excess / (1.f + 3.6f * excess);
        drumSample = copysignf(limited, drumSample);
      }
      sample = drumSample + sample303;
    }

    // Soft clipping/limiting
    sample *= 0.65f;
    if (sample > 1.0f)
      sample = 1.0f;
    if (sample < -1.0f)
      sample = -1.0f;


    float currentVolume = params[static_cast<int>(MiniAcidParamId::MainVolume)].value();
    buffer[i] = static_cast<int16_t>(sample * 32767.0f * currentVolume);

  }

  size_t copyCount = numSamples;
  if (copyCount > AUDIO_BUFFER_SAMPLES) copyCount = AUDIO_BUFFER_SAMPLES;
  for (size_t i = 0; i < copyCount; ++i) lastBuffer[i] = buffer[i];
  lastBufferCount = copyCount;
}

void MiniAcid::randomize303Pattern(int voiceIndex) {
  int idx = clamp303Voice(voiceIndex);
  PatternGenerator::generateRandom303Pattern(editSynthPattern(idx));
}

void MiniAcid::setParameter(MiniAcidParamId id, float value) {
  if (id == MiniAcidParamId::DrumEngine) {
    params[static_cast<int>(id)].setValue(value);
    baseKitIndex_ = params[static_cast<int>(id)].optionIndex();
    selectDrumEngine(baseKitIndex_);
    return;
  }
  applyParameter(id, value);
  globalBase_[static_cast<int>(id)] = params[static_cast<int>(id)].value();
}

void MiniAcid::applyParameter(MiniAcidParamId id, float value) {
  params[static_cast<int>(id)].setValue(value);
  if (id == MiniAcidParamId::DrumDistortion) {
    updateDrumDistortion(params[static_cast<int>(id)].value());
  }
  if (id == MiniAcidParamId::DrumCompression) {
    updateDrumCompression(params[static_cast<int>(id)].value());
  }
  if (id == MiniAcidParamId::DrumTransientAttack) {
    updateDrumTransientAttack(params[static_cast<int>(id)].value());
  }
  if (id == MiniAcidParamId::DrumTransientSustain) {
    updateDrumTransientSustain(params[static_cast<int>(id)].value());
  }
  if (id == MiniAcidParamId::DrumReverbMix) {
    updateDrumReverbMix(params[static_cast<int>(id)].value());
  }
  if (id == MiniAcidParamId::DrumReverbDecay) {
    updateDrumReverbDecay(params[static_cast<int>(id)].value());
  }
}

void MiniAcid::adjustParameter(MiniAcidParamId id, int steps) {
  const auto& control = params[static_cast<int>(id)];
  const float base = id == MiniAcidParamId::DrumEngine ? baseKitIndex_ : globalBase_[static_cast<int>(id)];
  setParameter(id, base + control.step() * steps);
}

void MiniAcid::randomizeDrumPattern() {
  PatternGenerator::generateRandomDrumPattern(sceneManager_.editCurrentDrumPattern());
}

void MiniAcid::updateDrumDistortion(float value) {
  float mix = value;
  if (mix < 0.0f) mix = 0.0f;
  if (mix > 1.0f) mix = 1.0f;
  float drive = 1.0f + mix * 9.0f;
  drumDistortion.setDrive(drive);
  drumDistortion.setMix(mix);
  drumDistortion.setEnabled(mix > 0.0001f);
}

void MiniAcid::updateDrumCompression(float value) {
  float amount = value;
  if (amount < 0.0f) amount = 0.0f;
  if (amount > 1.0f) amount = 1.0f;
  drumCompressor.setAmount(amount);
  drumCompressor.setMix(amount);
  drumCompressor.setEnabled(amount > 0.0001f);
}

void MiniAcid::updateDrumTransientAttack(float value) {
  if (value < -1.0f) value = -1.0f;
  if (value > 1.0f) value = 1.0f;
  drumTransientShaper.setAttackAmount(value);
}

void MiniAcid::updateDrumTransientSustain(float value) {
  if (value < -1.0f) value = -1.0f;
  if (value > 1.0f) value = 1.0f;
  drumTransientShaper.setSustainAmount(value);
}

void MiniAcid::updateDrumReverbMix(float value) {
  if (value < 0.0f) value = 0.0f;
  if (value > 1.0f) value = 1.0f;
  drumReverb.setMix(value);
}

void MiniAcid::updateDrumReverbDecay(float value) {
  if (value < 0.0f) value = 0.0f;
  if (value > 1.0f) value = 1.0f;
  drumReverb.setDecay(value);
}

std::string MiniAcid::sceneSnapshot() {
  syncSceneStateToManager();
  return sceneManager_.dumpCurrentScene();
}

std::string MiniAcid::currentSceneName() const {
  if (!sceneStorage_) return {};
  return sceneStorage_->getCurrentSceneName();
}

std::vector<std::string> MiniAcid::availableSceneNames() const {
  if (!sceneStorage_) return {};
  std::vector<std::string> names = sceneStorage_->getAvailableSceneNames();
  if (names.empty() && sceneStorage_) {
    std::string current = sceneStorage_->getCurrentSceneName();
    if (!current.empty()) names.push_back(current);
  }
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
  return names;
}

bool MiniAcid::loadSceneByName(const std::string& name) {
  if (!sceneStorage_) return false;
  std::string previousName = sceneStorage_->getCurrentSceneName();
  if (!sceneStorage_->setCurrentSceneName(name)) return false;

  if (!sceneStorage_->readScene(sceneManager_)) {
    sceneStorage_->setCurrentSceneName(previousName);
    return false;
  }
  upgradeAutomationOptionLanes();
  applySceneStateFromManager();
  return true;
}

bool MiniAcid::saveSceneAs(const std::string& name) {
  if (!sceneStorage_) return false;
  if (!sceneStorage_->setCurrentSceneName(name)) return false;
  saveSceneToStorage();
  return true;
}

bool MiniAcid::createNewSceneWithName(const std::string& name) {
  if (!sceneStorage_) return false;
  if (!sceneStorage_->setCurrentSceneName(name)) return false;
  sceneManager_.loadDefaultScene();
  applySceneStateFromManager();
  saveSceneToStorage();
  return true;
}

void MiniAcid::loadSceneFromStorage() {
  if (sceneStorage_) {
    if (sceneStorage_->readScene(sceneManager_)) {
      upgradeAutomationOptionLanes();
      return;
    }
    sceneStorage_->onStartupLoadFailure();
  }
  sceneManager_.loadDefaultScene();
  upgradeAutomationOptionLanes();
}

void MiniAcid::saveSceneToStorage() {
  if (!sceneStorage_) return;
  syncSceneStateToManager();
  sceneStorage_->writeScene(sceneManager_);
}

void MiniAcid::upgradeAutomationOptionLanes() {
  Scene& scene = sceneManager_.currentScene();
  for (int bank = 0; bank < kBankCount; ++bank) {
    for (int patternIdx = 0; patternIdx < Bank<SynthPattern>::kPatterns; ++patternIdx) {
      upgradeSynthSoundLanes(*this, scene.synthABanks[bank].patterns[patternIdx], 0);
      upgradeSynthSoundLanes(*this, scene.synthBBanks[bank].patterns[patternIdx], 1);
    }
  }
  const auto drumId = DrumAutomationParamId::DrumEngine;
  for (auto& bank : scene.drumBanks) {
    for (auto& pattern : bank.patterns) {
      upgradeSoundLane(pattern.automation[static_cast<int>(drumId)], drumParameter(drumId), true);
      pattern.automation[static_cast<int>(drumId)].resolveOptions(drumParameter(drumId));
      for (auto& entry : pattern.kitAutomation) {
        entry.handle = kitParameterHandle(entry.key);
        if (entry.handle >= 0 && kitParameters()[entry.handle].control.hasOptions())
          entry.lane.resolveOptions(kitParameters()[entry.handle].control);
      }
    }
  }
}

void MiniAcid::applySceneStateFromManager() {
  setBpm(sceneManager_.getBpm());
  const auto& values = sceneManager_.currentScene().kitBase;
  for (size_t handle = 0; handle < kitBase_.size(); ++handle) {
    const auto& descriptor = kitParameters()[handle];
    Parameter control = descriptor.control;
    auto saved = values.find(descriptor.key);
    if (saved != values.end()) control.setValue(saved->second);
    kitBase_[handle] = kitControlValue(descriptor, control.value());
    kitBaseAuthored_[handle] = saved != values.end();
    if (kitLive_[handle] < 0 && !kitBaseAuthored_[handle]) kitLive_[handle] = control.value();
  }
  const std::string& drumEngineName = sceneManager_.getDrumEngineName();
  if (!drumEngineName.empty()) {
    setDrumEngine(drumEngineName);
  }
  restoreKitBase();
  setParameter(MiniAcidParamId::DrumVolume, sceneManager_.getDrumVolume());
  setParameter(MiniAcidParamId::DrumDistortion, sceneManager_.getDrumDistortion());
  setParameter(MiniAcidParamId::DrumCompression, sceneManager_.getDrumCompression());
  setParameter(MiniAcidParamId::DrumTransientAttack, sceneManager_.getDrumTransientAttack());
  setParameter(MiniAcidParamId::DrumTransientSustain, sceneManager_.getDrumTransientSustain());
  setParameter(MiniAcidParamId::DrumReverbMix, sceneManager_.getDrumReverbMix());
  setParameter(MiniAcidParamId::DrumReverbDecay, sceneManager_.getDrumReverbDecay());
  mute303 = sceneManager_.getSynthMute(0);
  mute303_2 = sceneManager_.getSynthMute(1);

  muteKick = sceneManager_.getDrumMute(kDrumKickVoice);
  muteSnare = sceneManager_.getDrumMute(kDrumSnareVoice);
  muteHat = sceneManager_.getDrumMute(kDrumHatVoice);
  muteOpenHat = sceneManager_.getDrumMute(kDrumOpenHatVoice);
  muteMidTom = sceneManager_.getDrumMute(kDrumMidTomVoice);
  muteHighTom = sceneManager_.getDrumMute(kDrumHighTomVoice);
  muteRim = sceneManager_.getDrumMute(kDrumRimVoice);
  muteClap = sceneManager_.getDrumMute(kDrumClapVoice);
  for (int voice = 0; voice < 2; ++voice) {
    const auto& values = sceneManager_.getSynthParameters(voice);
    set303Parameter(TB303ParamId::Cutoff, values.cutoff, voice);
    set303Parameter(TB303ParamId::Resonance, values.resonance, voice);
    set303Parameter(TB303ParamId::EnvAmount, values.envAmount, voice);
    set303Parameter(TB303ParamId::EnvDecay, values.envDecay, voice);
    set303Parameter(TB303ParamId::Oscillator, values.oscType, voice);
    set303Parameter(TB303ParamId::FilterType, values.filterType, voice);
    set303Parameter(TB303ParamId::MainVolume, values.volume, voice);
    set303Parameter(TB303ParamId::Delay, sceneManager_.getSynthDelayEnabled(voice), voice);
    set303Parameter(TB303ParamId::Distortion, sceneManager_.getSynthDistortionEnabled(voice), voice);
  }
  distortion303.setEnabled(distortion303Enabled);
  distortion3032.setEnabled(distortion3032Enabled);
  delay303.setEnabled(delay303Enabled);
  delay3032.setEnabled(delay3032Enabled);

  patternModeDrumPatternIndex_ = sceneManager_.getCurrentDrumPatternIndex();
  patternModeSynthPatternIndex_[0] = sceneManager_.getCurrentSynthPatternIndex(0);
  patternModeSynthPatternIndex_[1] = sceneManager_.getCurrentSynthPatternIndex(1);
  songMode_ = sceneManager_.songMode();
  songPlayheadPosition_ = clampSongPosition(sceneManager_.getSongPosition());
  if (songMode_) {
    applySongPositionSelection();
  }
}

void MiniAcid::syncSceneStateToManager() {
  sceneManager_.setBpm(bpmValue);
  sceneManager_.setDrumEngineName(kDrumEngineOptions[baseKitIndex_]);
  sceneManager_.setDrumVolume(globalBase_[static_cast<int>(MiniAcidParamId::DrumVolume)]);
  sceneManager_.setDrumDistortion(globalBase_[static_cast<int>(MiniAcidParamId::DrumDistortion)]);
  sceneManager_.setDrumCompression(globalBase_[static_cast<int>(MiniAcidParamId::DrumCompression)]);
  sceneManager_.setDrumTransientAttack(globalBase_[static_cast<int>(MiniAcidParamId::DrumTransientAttack)]);
  sceneManager_.setDrumTransientSustain(globalBase_[static_cast<int>(MiniAcidParamId::DrumTransientSustain)]);
  sceneManager_.setDrumReverbMix(globalBase_[static_cast<int>(MiniAcidParamId::DrumReverbMix)]);
  sceneManager_.setDrumReverbDecay(globalBase_[static_cast<int>(MiniAcidParamId::DrumReverbDecay)]);
  sceneManager_.setSynthMute(0, mute303);
  sceneManager_.setSynthMute(1, mute303_2);

  sceneManager_.setDrumMute(kDrumKickVoice, muteKick);
  sceneManager_.setDrumMute(kDrumSnareVoice, muteSnare);
  sceneManager_.setDrumMute(kDrumHatVoice, muteHat);
  sceneManager_.setDrumMute(kDrumOpenHatVoice, muteOpenHat);
  sceneManager_.setDrumMute(kDrumMidTomVoice, muteMidTom);
  sceneManager_.setDrumMute(kDrumHighTomVoice, muteHighTom);
  sceneManager_.setDrumMute(kDrumRimVoice, muteRim);
  sceneManager_.setDrumMute(kDrumClapVoice, muteClap);
  sceneManager_.setSynthDistortionEnabled(0, synthParameterBase(TB303ParamId::Distortion, 0) != 0);
  sceneManager_.setSynthDistortionEnabled(1, synthParameterBase(TB303ParamId::Distortion, 1) != 0);
  sceneManager_.setSynthDelayEnabled(0, synthParameterBase(TB303ParamId::Delay, 0) != 0);
  sceneManager_.setSynthDelayEnabled(1, synthParameterBase(TB303ParamId::Delay, 1) != 0);
  sceneManager_.setSongMode(songMode_);
  int songPosToStore = songMode_ ? songPlayheadPosition_ : sceneManager_.getSongPosition();
  sceneManager_.setSongPosition(clampSongPosition(songPosToStore));

  for (int voice = 0; voice < 2; ++voice) {
    SynthParameters values;
    values.cutoff = synthParameterBase(TB303ParamId::Cutoff, voice);
    values.resonance = synthParameterBase(TB303ParamId::Resonance, voice);
    values.envAmount = synthParameterBase(TB303ParamId::EnvAmount, voice);
    values.envDecay = synthParameterBase(TB303ParamId::EnvDecay, voice);
    values.oscType = static_cast<int>(synthParameterBase(TB303ParamId::Oscillator, voice));
    values.filterType = static_cast<int>(synthParameterBase(TB303ParamId::FilterType, voice));
    values.volume = synthParameterBase(TB303ParamId::MainVolume, voice);
    sceneManager_.setSynthParameters(voice, values);
  }
}


int dorian_intervals[7] = {0, 2, 3, 5, 7, 9, 10};
int phrygian_intervals[7] = {0, 1, 3, 5, 7, 8, 10};

void PatternGenerator::generateRandom303Pattern(SynthPattern& pattern) {
  int rootNote = 26;

  for (int i = 0; i < SynthPattern::kSteps; ++i) {
    int r = rand() % 10;
    if (r < 7) {
      pattern.steps[i].note = rootNote + dorian_intervals[rand() % 7] + 12 * (rand() % 3);
    } else {
      pattern.steps[i].note = -1; // 30% chance of rest
    }

    // Random accent (30% chance)
    pattern.steps[i].accent = (rand() % 100) < 30;

    // Random slide (20% chance)
    pattern.steps[i].slide = (rand() % 100) < 20;
  }
}

void PatternGenerator::generateRandomDrumPattern(DrumPatternSet& patternSet) {
  const int stepCount = DrumPattern::kSteps;
  const int drumVoiceCount = DrumPatternSet::kVoices;

  for (int v = 0; v < drumVoiceCount; ++v) {
    for (int i = 0; i < stepCount; ++i) {
      patternSet.voices[v].steps[i].hit = false;
    }
  }
  for (int i = 0; i < stepCount; ++i) {
    patternSet.accents[i] = false;
  }

  for (int i = 0; i < stepCount; ++i) {
    bool accentStep = false;
    if (drumVoiceCount > kDrumKickVoice) {
      if (i % 4 == 0 || (rand() % 100) < 20) {
        patternSet.voices[kDrumKickVoice].steps[i].hit = true;
      } else {
        patternSet.voices[kDrumKickVoice].steps[i].hit = false;
      }
      accentStep = accentStep ||
                   (patternSet.voices[kDrumKickVoice].steps[i].hit && (rand() % 100) < 35);
    }

    if (drumVoiceCount > kDrumSnareVoice) {
      if (i % 4 == 2 || (rand() % 100) < 15) {
        patternSet.voices[kDrumSnareVoice].steps[i].hit = (rand() % 100) < 80;
      } else {
        patternSet.voices[kDrumSnareVoice].steps[i].hit = false;
      }
      accentStep = accentStep ||
                   (patternSet.voices[kDrumSnareVoice].steps[i].hit && (rand() % 100) < 30);
    }

    bool hatVal = false;
    if (drumVoiceCount > kDrumHatVoice) {
      if ((rand() % 100) < 90) {
        hatVal = (rand() % 100) < 80;
      } else {
        hatVal = false;
      }
      patternSet.voices[kDrumHatVoice].steps[i].hit = hatVal;
      accentStep = accentStep || (hatVal && (rand() % 100) < 20);
    }

    bool openVal = false;
    if (drumVoiceCount > kDrumOpenHatVoice) {
      openVal = (i % 4 == 3 && (rand() % 100) < 65) || ((rand() % 100) < 20 && hatVal);
      patternSet.voices[kDrumOpenHatVoice].steps[i].hit = openVal;
      accentStep = accentStep || (openVal && (rand() % 100) < 25);
      if (openVal && drumVoiceCount > kDrumHatVoice) {
        patternSet.voices[kDrumHatVoice].steps[i].hit = false;
      }
    }

    if (drumVoiceCount > kDrumMidTomVoice) {
      bool midTom = (i % 8 == 4 && (rand() % 100) < 75) || ((rand() % 100) < 8);
      patternSet.voices[kDrumMidTomVoice].steps[i].hit = midTom;
      accentStep = accentStep || (midTom && (rand() % 100) < 35);
    }

    if (drumVoiceCount > kDrumHighTomVoice) {
      bool highTom = (i % 8 == 6 && (rand() % 100) < 70) || ((rand() % 100) < 6);
      patternSet.voices[kDrumHighTomVoice].steps[i].hit = highTom;
      accentStep = accentStep || (highTom && (rand() % 100) < 35);
    }

    if (drumVoiceCount > kDrumRimVoice) {
      bool rim = (i % 4 == 1 && (rand() % 100) < 25);
      patternSet.voices[kDrumRimVoice].steps[i].hit = rim;
      accentStep = accentStep || (rim && (rand() % 100) < 30);
    }

    if (drumVoiceCount > kDrumClapVoice) {
      bool clap = false;
      if (i % 4 == 2) {
        clap = (rand() % 100) < 80;
      } else {
        clap = (rand() % 100) < 5;
      }
      patternSet.voices[kDrumClapVoice].steps[i].hit = clap;
      accentStep = accentStep || (clap && (rand() % 100) < 30);
    }
    patternSet.accents[i] = accentStep;
  }
}
