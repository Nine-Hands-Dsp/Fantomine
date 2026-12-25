#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "FantomineDSP.h"
#include "NineHandsPresets.h"
#include "NineHandsSize.h"

//==============================================================================
struct FactoryPreset
{
    const char* name;
    float glide, range, tone, vibrato, speed, blend;
    int octave, pedalMode;
};

//==============================================================================
class FantomineAudioProcessor : public juce::AudioProcessor,
                                private juce::AudioProcessorValueTreeState::Listener,
                                private juce::Timer
{
public:
    FantomineAudioProcessor();
    ~FantomineAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Fantomine"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.5; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==========================================================================
    juce::AudioProcessorValueTreeState apvts;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    // presets
    static const std::vector<FactoryPreset>& getFactoryPresets();
    void loadFactoryPreset (int index);
    std::atomic<int> currentPreset { 0 };      // 0.. usine, puis userIndex / editedIndex de NineHandsPresets.h
    std::atomic<int> presetCounter { 0 };      // +1 a chaque preset charge : la fenetre affiche son nom tout de suite
    void writePreset (juce::XmlElement&) const;        // presets du dossier choisi (NineHandsPresets.h)
    void readPreset (const juce::XmlElement&);
    NineHandsPresets::Library presets { JucePlugin_Name, [this] (juce::XmlElement& x) { writePreset (x); }, [this] (const juce::XmlElement& x) { readPreset (x); },
                                        [this] { currentPreset = NineHandsPresets::userIndex; ++presetCounter; }, [] (NineHandsPresets::Library& l) { l.importSlots (getUserPresetFile()); } };

    // MIDI : pédales d'expression (une par cible) et footswitch
    // v1.3 : MIDI Learn sur toutes les commandes (GLIDE, RANGE, TONE et le sens de la pédale en plus)
    enum MidiTarget { kPitch = 0, kOctave, kVibrato, kSpeed, kBlend, kGlide, kRange, kTone, kPedalMode, kNumTargets };
    static const char* getTargetName (int t);
    void assignCC (int target, int cc);          // target 0..4 ou kLearnFootswitch ; retire ce CC des autres cibles
    static float shapePedal (float e, bool bipolar);
    // course réelle des pédales d'expression (0 = PITCH, 1 = OCTAVE), apprise automatiquement
    std::atomic<float> pedalMin[2] { { 1.0f }, { 1.0f } }, pedalMax[2] { { 0.0f }, { 0.0f } };
    void resetPedalRange (int which) { pedalMin[which].store (1.0f); pedalMax[which].store (0.0f); }
    juce::String pedalRangeText (int which) const;
    std::array<std::atomic<int>, kNumTargets> targetCC { { { -1 }, { -1 }, { -1 }, { -1 }, { -1 }, { -1 }, { -1 }, { -1 }, { -1 } } };  // -1 = non assigné
    std::atomic<int>  pendingProgram { -1 };     // Program Change recu (thread audio), applique par le timer
    std::atomic<bool> midiFsLatching { false };  // footswitch MIDI : true = latching (127 = on / 0 = off), false = appui / relache (bascule a chaque appui)
    std::atomic<int>  footswitchCC { -1 };     // -1 = non assigné (utiliser le MIDI learn du DAW)
    static constexpr int kLearnFootswitch = 100;
    std::atomic<int>  learnTarget  { -1 };     // -1 = rien, 0..8 = cible, kLearnFootswitch = footswitch
    std::atomic<int>  lastLearned  { -1 };     // dernière cible apprise (lue et remise à -1 par la fenêtre)
    void resetMidiMap();                       // v1.4.1 : efface toutes les assignations (aucun CC par défaut)

    // octave pilotée en continu par une pédale
    std::atomic<bool>  shiftActive { false };
    std::atomic<float> uiOctave { 0.0f };      // décalage réel en octaves (-1..+1) pour le levier
    std::atomic<float> midiActivity { 0.0f };  // clignotement "MIDI" sur l'afficheur
    std::atomic<int>   lastCCSeen { -1 };

    // footswitch (appelé par l'interface ou par le MIDI)
    void footswitchDown();
    void footswitchUp();
    std::atomic<bool> footswitchPressed { false };

    // infos pour l'interface
    std::atomic<float> uiMidi { 57.0f }, uiAmp { 0.0f }, uiExpression { 0.0f };
    std::atomic<bool>  uiNote { false };
    std::array<double, 12> getHarmonicsSnapshot() const;

    // taille de fenêtre choisie au menu pour cette instance : 0 = 60 %, 1 = 75 %, 2 = 100 %,
    // -1 = pas de taille choisie pour cette instance (taille par défaut des nouvelles fenêtres)
    NineHandsSize::OwnSize ownSize;          // taille choisie pour cette fenêtre, enregistrée avec le projet

    static constexpr int kStateVersion = 1;

private:
    void parameterChanged (const juce::String& id, float newValue) override;
    void handleMidiMessage (const juce::MidiMessage& m);
    void renderSegment (const float* in, float* out, int len);
    // CC -> réglage : valeur jouée tout de suite par le son, avant que le DAW n'ait reçu la nouvelle valeur
    void setLive (int qi, float plain);
    float effective (int qi, const std::atomic<float>* raw);
    const std::atomic<float>* queuedRaw (int qi) const;
    float mapPedal (int which, float raw);
    void applyValues (float glide, float range, float tone, float vib, float speed,
                      float blend, int octave, int pedalMode);
    static juce::File getUserPresetFile();     // anciens emplacements User 1-9

    fantomine::TheremEngine engine;
    fantomine::Params params;

    std::atomic<float>* pGlide = nullptr; std::atomic<float>* pRange = nullptr;
    std::atomic<float>* pTone = nullptr;  std::atomic<float>* pVib = nullptr;
    std::atomic<float>* pSpeed = nullptr; std::atomic<float>* pBlend = nullptr;
    std::atomic<float>* pOctave = nullptr; std::atomic<float>* pPedalMode = nullptr;
    std::atomic<float>* pBypass = nullptr; std::atomic<float>* pHold = nullptr;
    std::atomic<float>* pShift = nullptr; std::atomic<float>* pShiftRange = nullptr;
    std::atomic<float>* pInvert = nullptr;

    // la pédale peut venir du paramètre (automation / MIDI learn du DAW) ou du CC direct
    std::atomic<float> expressionValue { 0.0f };
    int ccMSB = 0;  // pour les CC 14 bits (CC 0..31 + LSB 32..63)

    // footswitch : appui long (> 600 ms) = HOLD
    void checkLongPress();
    std::atomic<double> footDownTimeMs { -1.0 };
    std::atomic<bool> longPressFired { false };
    void setParam (const char* id, float plainValue);

    // Anti-gel v2 (NINE HANDS | DSP) : valeurs demandées depuis le thread audio (MIDI, footswitch MIDI),
    // transmises à l'hôte par le timer du processeur (60 Hz, thread message)
    void timerCallback() override;
    static constexpr int kNumQueued = 10;     // cible t (1..8) -> file t + 1
    juce::RangedAudioParameter* queuedParam[kNumQueued] {};
    void setQueuedIndex (int qi, float plainValue);
    static const char* queuedId (int i);
    void setParamQueued (const char* id, float plainValue);
    float queuedOrCurrent (const char* id, const std::atomic<float>* current) const;
    std::atomic<float> pendingValue[kNumQueued];
    std::atomic<bool>  pendingSet[kNumQueued];
    bool  liveOn[kNumQueued] {};                 // thread audio seulement
    float liveVal[kNumQueued] {}, liveSeen[kNumQueued] {};

    // bypass en fondu
    juce::SmoothedValue<float> wetGain;
    juce::AudioBuffer<float> monoIn, monoOut;

    std::array<std::atomic<float>, 12> harmonics {};   // pas de verrou partagé audio / interface (anti-gel v2)

    std::atomic<bool> applyingPreset { false };
    int currentProgram = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FantomineAudioProcessor)
};
