#include "PluginProcessor.h"
#include "NineHandsFolder.h"
#include "PluginEditor.h"

namespace
{
    constexpr double kLongPressMs = 600.0;
    const juce::StringArray kParamIds { "glide", "range", "tone", "vibrato", "speed", "blend", "octave", "pedalMode" };
}

//==============================================================================
const std::vector<FactoryPreset>& FantomineAudioProcessor::getFactoryPresets()
{
    //                         name                 glide range tone  vib   speed blend oct mode(0 UP,1 DOWN,2 BIP)
    static const std::vector<FactoryPreset> presets {
        { "Classic Theremin",      0.35f, 12.f, 0.35f, 0.30f, 0.45f, 0.75f,  0, 0 },
        { "Clara (Pure Sine)",     0.45f, 12.f, 0.05f, 0.35f, 0.40f, 0.85f,  0, 0 },
        { "Sci-Fi Swoop",          0.80f, 24.f, 0.40f, 0.15f, 0.55f, 0.90f,  0, 2 },
        { "Ghost Choir +1",        0.30f,  7.f, 0.55f, 0.30f, 0.40f, 0.60f,  1, 0 },
        { "Spectre Bass -1",       0.25f, 12.f, 0.45f, 0.10f, 0.35f, 0.65f, -1, 1 },
        { "Saucer Wobble",         0.55f,  5.f, 0.30f, 0.85f, 0.85f, 0.85f,  0, 2 },
        { "Haunted Lead",          0.15f,  2.f, 0.70f, 0.40f, 0.50f, 0.70f,  0, 0 },
        { "Ondes Blend",           0.40f, 12.f, 0.60f, 0.25f, 0.45f, 0.45f,  0, 0 },
        { "Slow Phantom",          1.00f, 24.f, 0.20f, 0.25f, 0.30f, 1.00f,  0, 1 },
        { "Tight Tracker",         0.02f,  2.f, 0.25f, 0.00f, 0.50f, 0.80f,  0, 0 },
        { "Reed Wraith",           0.30f, 12.f, 1.00f, 0.35f, 0.50f, 0.80f,  0, 0 },
        { "Drone Ghost (Hold)",    0.60f, 12.f, 0.30f, 0.20f, 0.35f, 0.70f, -1, 2 },
    };
    return presets;
}

// Une pédale = une fonction : un CC appris pour une cible est retiré des autres cibles
// (sinon la pédale d'octave, souvent sur le CC 11, courbait aussi la hauteur et faussait les notes).
void FantomineAudioProcessor::assignCC (int target, int cc)
{
    for (int t = 0; t < kNumTargets; ++t)
        if (t != target && targetCC[(size_t) t].load() == cc) targetCC[(size_t) t].store (-1);
    if (target != kLearnFootswitch && footswitchCC.load() == cc) footswitchCC.store (-1);

    if (target == kLearnFootswitch) footswitchCC.store (cc);
    else                            targetCC[(size_t) target].store (cc);

    // la hauteur repart à zéro si sa pédale vient d'être retirée
    if (targetCC[kPitch].load() < 0) expressionValue.store (0.0f);
}

void FantomineAudioProcessor::resetMidiMap()
{
    learnTarget.store (-1);
    for (int t = 0; t < kNumTargets; ++t) targetCC[(size_t) t].store (-1);
    footswitchCC.store (-1);
    expressionValue.store (0.0f);
}

// Courbe de pédale : zone morte au talon (et au centre en BIPOLAR) et fin de course atteinte avant la butée.
// Une pédale d'expression envoie rarement 0 pile au talon : sans cette zone, la voix restait désaccordée.
float FantomineAudioProcessor::shapePedal (float e, bool bipolar)
{
    constexpr float dead = 0.04f, top = 0.97f;
    e = juce::jlimit (0.0f, 1.0f, e);
    if (! bipolar) return juce::jlimit (0.0f, 1.0f, (e - dead) / (top - dead));
    const float d = e - 0.5f;
    const float a = juce::jlimit (0.0f, 1.0f, (std::abs (d) - dead * 0.5f) / (0.5f - dead * 0.5f - (1.0f - top)));
    return 0.5f + (d < 0 ? -0.5f : 0.5f) * a;
}

const char* FantomineAudioProcessor::getTargetName (int t)
{
    static const char* n[] = { "PITCH", "OCTAVE", "VIBRATO", "SPEED", "BLEND", "GLIDE", "RANGE", "TONE", "PEDAL MODE" };
    if (t == kLearnFootswitch) return "BYPASS";
    return juce::isPositiveAndBelow (t, (int) kNumTargets) ? n[t] : "";
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout FantomineAudioProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    auto pct = AudioParameterFloatAttributes().withStringFromValueFunction (
        [] (float v, int) { return String (roundToInt (v * 100.0f)) + " %"; });

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "glide", 1 },   "Glide",   NormalisableRange<float> (0.f, 1.f), 0.35f, pct));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "range", 1 },   "Range",   NormalisableRange<float> (1.f, 24.f, 1.f), 12.f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String::fromUTF8 ("\xc2\xb1") + String (roundToInt (v)) + " st"; })));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 },    "Tone",    NormalisableRange<float> (0.f, 1.f), 0.35f, pct));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "vibrato", 1 }, "Vibrato", NormalisableRange<float> (0.f, 1.f), 0.30f, pct));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "speed", 1 },   "Speed",   NormalisableRange<float> (0.f, 1.f), 0.45f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (3.0 * std::pow (3.0, (double) v), 1) + " Hz"; })));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "blend", 1 },   "Blend",   NormalisableRange<float> (0.f, 1.f), 0.75f, pct));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "octave", 1 }, "Octave", StringArray { "-1", "0", "+1" }, 1));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "octavePedal", 1 }, "Octave Pedal", NormalisableRange<float> (0.f, 1.f), 0.5f, pct));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "octavePedalRange", 1 }, "Octave Pedal Range",
                                                         StringArray { "-1 > +1 oct", "0 > +1 oct", "0 > -1 oct" }, 0));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "pedalMode", 1 }, "Pedal Mode", StringArray { "Up", "Down", "Bipolar" }, 0));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "expression", 1 }, "Expression", NormalisableRange<float> (0.f, 1.f), 0.0f, pct));
    // v1.3.1 : sens des pédales d'expression MIDI inversé par défaut (comme Crycat et Wharry)
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "invert", 1 }, "MIDI Pedal Invert", true));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "hold", 1 },   "Hold",   false));

    return { p.begin(), p.end() };
}

//==============================================================================
FantomineAudioProcessor::FantomineAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "FantomineState", createLayout())
{
    pGlide = apvts.getRawParameterValue ("glide");
    pRange = apvts.getRawParameterValue ("range");
    pTone  = apvts.getRawParameterValue ("tone");
    pVib   = apvts.getRawParameterValue ("vibrato");
    pSpeed = apvts.getRawParameterValue ("speed");
    pBlend = apvts.getRawParameterValue ("blend");
    pOctave = apvts.getRawParameterValue ("octave");
    pPedalMode = apvts.getRawParameterValue ("pedalMode");
    pBypass = apvts.getRawParameterValue ("bypass");
    pShift = apvts.getRawParameterValue ("octavePedal");
    pShiftRange = apvts.getRawParameterValue ("octavePedalRange");
    pHold   = apvts.getRawParameterValue ("hold");
    pInvert = apvts.getRawParameterValue ("invert");

    apvts.addParameterListener ("expression", this);
    apvts.addParameterListener ("octavePedal", this);
    for (auto& id : kParamIds) apvts.addParameterListener (id, this);

    for (int i = 0; i < kNumQueued; ++i) { pendingValue[i] = 0.0f; pendingSet[i] = false; queuedParam[i] = apvts.getParameter (queuedId (i)); }
    for (auto& h : harmonics) h.store (0.0f);

    loadUserPresetsFromDisk();
    startTimerHz (60);
}

FantomineAudioProcessor::~FantomineAudioProcessor()
{
    stopTimer();
    apvts.removeParameterListener ("expression", this);
    apvts.removeParameterListener ("octavePedal", this);
    for (auto& id : kParamIds) apvts.removeParameterListener (id, this);
}

void FantomineAudioProcessor::parameterChanged (const juce::String& id, float newValue)
{
    if (id == "expression")
        expressionValue.store (newValue);
    else if (id == "octavePedal")
        shiftActive.store (true);                 // la pédale prend la main sur le levier d'octave
    else
    {
        if (id == "octave") shiftActive.store (false);   // levier touché (ou preset) : retour aux 3 positions
        if (! applyingPreset.load()) presetDirty.store (true);
    }
}

//==============================================================================
bool FantomineAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in  = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    if (in  != juce::AudioChannelSet::mono() && in  != juce::AudioChannelSet::stereo()) return false;
    return true;
}

void FantomineAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate);
    wetGain.reset (sampleRate, 0.012);
    wetGain.setCurrentAndTargetValue (pBypass->load() > 0.5f ? 0.0f : 1.0f);
    monoIn.setSize (1, samplesPerBlock, false, false, true);
    monoOut.setSize (1, samplesPerBlock, false, false, true);
}

//==============================================================================
void FantomineAudioProcessor::setParam (const char* id, float plainValue)
{
    if (auto* p = apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
}

// Anti-gel v2 (NINE HANDS | DSP) : jamais d'appel à l'hôte (setValueNotifyingHost) ni d'allocation depuis le
// thread audio. Le MIDI et le footswitch (qui peut être piloté en MIDI) mettent la valeur en file ;
// le timer du processeur (thread message) la transmet au DAW et à la fenêtre.
const char* FantomineAudioProcessor::queuedId (int i)
{
    static const char* ids[kNumQueued] = { "hold", "bypass", "octavePedal", "vibrato", "speed", "blend", "glide", "range", "tone", "pedalMode" };
    return ids[juce::jlimit (0, kNumQueued - 1, i)];
}

void FantomineAudioProcessor::setParamQueued (const char* id, float plainValue)
{
    for (int i = 0; i < kNumQueued; ++i)
        if (std::strcmp (id, queuedId (i)) == 0)
        {
            pendingValue[i].store (plainValue, std::memory_order_relaxed);
            pendingSet[i].store (true, std::memory_order_release);
            return;
        }
}

void FantomineAudioProcessor::setQueuedIndex (int qi, float plainValue)
{
    if (qi < 0 || qi >= kNumQueued) return;
    pendingValue[qi].store (plainValue, std::memory_order_relaxed);
    pendingSet[qi].store (true, std::memory_order_release);
}

// bascule : part de la valeur en file si elle existe, sinon de la valeur courante
float FantomineAudioProcessor::queuedOrCurrent (const char* id, const std::atomic<float>* current) const
{
    for (int i = 0; i < kNumQueued; ++i)
        if (std::strcmp (id, queuedId (i)) == 0 && pendingSet[i].load (std::memory_order_acquire))
            return pendingValue[i].load (std::memory_order_relaxed);
    return current->load (std::memory_order_relaxed);
}

void FantomineAudioProcessor::timerCallback()
{
    for (int i = 0; i < kNumQueued; ++i)
        if (pendingSet[i].exchange (false, std::memory_order_acquire))
            if (auto* p = apvts.getParameter (queuedId (i)))
                p->setValueNotifyingHost (p->convertTo0to1 (pendingValue[i].load (std::memory_order_relaxed)));
    const int pc = pendingProgram.exchange (-1);
    if (pc >= 0 && pc < getNumPrograms())                   // Program Change = presets d'usine
    {
        setCurrentProgram (pc);
        updateHostDisplay (juce::AudioProcessor::ChangeDetails().withProgramChanged (true));
    }
}

void FantomineAudioProcessor::footswitchDown()
{
    if (footswitchPressed.exchange (true)) return;
    footDownTimeMs.store (juce::Time::getMillisecondCounterHiRes());
    longPressFired.store (false);
}

void FantomineAudioProcessor::footswitchUp()
{
    if (! footswitchPressed.exchange (false)) return;
    footDownTimeMs.store (-1.0);

    if (longPressFired.load()) return;   // l'appui long a déjà agi

    // appui court : sort du HOLD s'il est actif, sinon bascule le bypass
    if (queuedOrCurrent ("hold", pHold) > 0.5f)
        setParamQueued ("hold", 0.0f);
    else
        setParamQueued ("bypass", queuedOrCurrent ("bypass", pBypass) > 0.5f ? 0.0f : 1.0f);
}

void FantomineAudioProcessor::checkLongPress()
{
    const double t0 = footDownTimeMs.load();
    if (t0 < 0.0 || longPressFired.load()) return;
    if (juce::Time::getMillisecondCounterHiRes() - t0 >= kLongPressMs)
    {
        longPressFired.store (true);
        if (queuedOrCurrent ("bypass", pBypass) > 0.5f) setParamQueued ("bypass", 0.0f);   // HOLD rallume la pédale
        setParamQueued ("hold", queuedOrCurrent ("hold", pHold) > 0.5f ? 0.0f : 1.0f);
    }
}

//==============================================================================
// un message MIDI, traité à sa place exacte dans le bloc (le son change à l'échantillon près)
void FantomineAudioProcessor::handleMidiMessage (const juce::MidiMessage& m)
{
    {
        if (m.isProgramChange()) return;            // Program Change ignore (menu final)
        if (! m.isController()) return;

        const int cc = m.getControllerNumber();
        const int val = m.getControllerValue();
        lastCCSeen.store (cc);
        midiActivity.store (1.0f);

        // MIDI learn depuis le menu clic droit (le CC appris ne fait rien d'autre dans ce message)
        const int learn = learnTarget.load();
        if (cc < 120 && (learn == kLearnFootswitch || (learn >= 0 && learn < kNumTargets && (learn != kPitch || cc < 32 || cc > 63))))
        {
            assignCC (learn, cc);
            lastLearned.store (learn);
            learnTarget.store (-1);
            return;
        }

        const float v = (float) val / 127.0f;
        // inversion (menu « Invert MIDI pedal direction », active par défaut) : pédales PITCH et OCTAVE seulement
        const bool inv = pInvert->load (std::memory_order_relaxed) > 0.5f;
        const int pitchCC = targetCC[kPitch].load();
        if (cc == pitchCC)
        {
            ccMSB = val;
            const float e = mapPedal (0, v);
            expressionValue.store (inv ? 1.0f - e : e);
        }
        else if (pitchCC >= 0 && pitchCC < 32 && cc == pitchCC + 32)
        {
            // LSB d'un CC 14 bits : résolution de 16384 pas
            const float e = mapPedal (0, (float) ((ccMSB << 7) | val) / 16383.0f);
            expressionValue.store (inv ? 1.0f - e : e);
        }

        // chaque CC pilote une seule cible (voir assignCC) ; cible t -> file t + 1
        for (int t = kOctave; t < kNumTargets; ++t)
            if (cc == targetCC[(size_t) t].load())
            {
                float plain;
                if (t == kPedalMode) plain = (float) juce::jmin (2, val * 3 / 128);       // 3 positions UP / DOWN / BIPOLAR
                else if (t == kOctave)
                {
                    const float e = mapPedal (1, v);
                    plain = queuedParam[t + 1]->convertFrom0to1 (inv ? 1.0f - e : e);
                    shiftActive.store (true);                                         // la pédale prend la main sur le levier, tout de suite
                }
                else plain = queuedParam[t + 1]->convertFrom0to1 (v);                 // le potard suit la pédale
                setLive (t + 1, plain);                                               // le son suit tout de suite (rendu hors ligne compris)
                setQueuedIndex (t + 1, plain);
            }

        if (cc == footswitchCC.load())
        {
            if (midiFsLatching.load()) setParamQueued ("bypass", val >= 64 ? 0.0f : 1.0f);   // latching : 127 = on, 0 = off
            else if (val >= 64) footswitchDown(); else footswitchUp();
        }
    }
}

void FantomineAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int numIn  = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();

    checkLongPress();

    if (monoIn.getNumSamples() < n)
    {
        monoIn.setSize (1, n, false, false, true);
        monoOut.setSize (1, n, false, false, true);
    }

    // entrée : somme mono
    auto* mi = monoIn.getWritePointer (0);
    if (numIn > 0)
    {
        juce::FloatVectorOperations::copy (mi, buffer.getReadPointer (0), n);
        for (int c = 1; c < numIn; ++c)
            juce::FloatVectorOperations::add (mi, buffer.getReadPointer (c), n);
        if (numIn > 1) juce::FloatVectorOperations::multiply (mi, 1.0f / (float) numIn, n);
    }
    else juce::FloatVectorOperations::clear (mi, n);

    // le bloc est découpé aux instants des messages MIDI : chaque CC agit à l'échantillon près
    auto* mo = monoOut.getWritePointer (0);
    int pos = 0;
    for (const auto meta : midi)
    {
        const int at = juce::jlimit (0, n, meta.samplePosition);
        if (at > pos) { renderSegment (mi + pos, mo + pos, at - pos); pos = at; }
        handleMidiMessage (meta.getMessage());
    }
    if (pos < n) renderSegment (mi + pos, mo + pos, n - pos);

    // bypass avec fondu de 12 ms (pas de clic)
    wetGain.setTargetValue (pBypass->load() > 0.5f ? 0.0f : 1.0f);
    for (int i = 0; i < n; ++i)
    {
        const float w = wetGain.getNextValue();
        mo[i] = mi[i] + w * (mo[i] - mi[i]);
    }

    for (int c = 0; c < numOut; ++c)
        buffer.copyFrom (c, 0, monoOut, 0, 0, n);

    // infos interface
    uiMidi.store ((float) engine.displayMidi);
    uiAmp.store ((float) engine.displayAmp);
    uiNote.store (engine.noteDetected);
    uiExpression.store (params.expression);
    const auto& h = engine.getHarmonics();
    for (size_t i = 0; i < harmonics.size(); ++i) harmonics[i].store ((float) h[i], std::memory_order_relaxed);
}

void FantomineAudioProcessor::renderSegment (const float* in, float* out, int len)
{
    params.glide      = effective (6, pGlide);
    params.rangeSemis = effective (7, pRange);
    params.tone       = effective (8, pTone);
    params.vibrato    = effective (3, pVib);
    params.speed      = effective (4, pSpeed);
    params.blend      = effective (5, pBlend);
    if (shiftActive.load())
    {
        const int wr = juce::roundToInt (pShiftRange->load());
        const float w = shapePedal (effective (2, pShift), wr == 0);
        switch (wr)
        {
            case 1:  params.octaveSemis =  12.0f * w; break;            // talon 0, pointe +1 octave
            case 2:  params.octaveSemis = -12.0f * w; break;            // talon 0, pointe -1 octave
            default: params.octaveSemis = -12.0f + 24.0f * w; break;    // talon -1, milieu 0, pointe +1
        }
    }
    else
        params.octaveSemis = 12.0f * (float) (juce::roundToInt (pOctave->load()) - 1);
    uiOctave.store (params.octaveSemis / 12.0f);
    params.pedalMode  = juce::roundToInt (effective (9, pPedalMode));
    params.expression = shapePedal (expressionValue.load(), params.pedalMode == 2);
    params.hold       = pHold->load() > 0.5f;
    engine.process (in, out, len, params);
}

// valeur jouée : celle du dernier CC tant que rien d'autre (souris, automation, preset) n'a changé le réglage
void FantomineAudioProcessor::setLive (int qi, float plain)
{
    if (qi < 0 || qi >= kNumQueued || queuedRaw (qi) == nullptr) return;
    if (! liveOn[qi]) { liveOn[qi] = true; liveSeen[qi] = queuedRaw (qi)->load (std::memory_order_relaxed); }
    liveVal[qi] = plain;
}

float FantomineAudioProcessor::effective (int qi, const std::atomic<float>* raw)
{
    const float now = raw->load (std::memory_order_relaxed);
    if (! liveOn[qi]) return now;
    if (std::abs (now - liveSeen[qi]) > 1.0e-5f)
    {
        liveSeen[qi] = now;
        if (std::abs (now - liveVal[qi]) > 1.0e-3f * (1.0f + std::abs (liveVal[qi]))) { liveOn[qi] = false; return now; }
    }
    return liveVal[qi];
}

const std::atomic<float>* FantomineAudioProcessor::queuedRaw (int qi) const
{
    switch (qi)
    {
        case 2: return pShift;  case 3: return pVib;   case 4: return pSpeed; case 5: return pBlend;
        case 6: return pGlide;  case 7: return pRange; case 8: return pTone;  case 9: return pPedalMode;
        default: return nullptr;
    }
}

// course réelle de la pédale (0 = hauteur, 1 = octave) : apprise sur ce qu'elle envoie, pour atteindre 0 et 100 % exacts
float FantomineAudioProcessor::mapPedal (int which, float raw)
{
    auto& lo = pedalMin[which]; auto& hi = pedalMax[which];
    if (raw < lo.load (std::memory_order_relaxed)) lo.store (raw, std::memory_order_relaxed);
    if (raw > hi.load (std::memory_order_relaxed)) hi.store (raw, std::memory_order_relaxed);
    const float a = lo.load (std::memory_order_relaxed), b = hi.load (std::memory_order_relaxed);
    return b - a > 0.5f ? juce::jlimit (0.0f, 1.0f, (raw - a) / (b - a)) : raw;
}

juce::String FantomineAudioProcessor::pedalRangeText (int which) const
{
    const float a = pedalMin[which].load(), b = pedalMax[which].load();
    if (b - a <= 0.5f) return "auto";
    return "auto " + juce::String (juce::roundToInt (a * 127.0f)) + " - " + juce::String (juce::roundToInt (b * 127.0f));
}

std::array<double, 12> FantomineAudioProcessor::getHarmonicsSnapshot() const
{
    std::array<double, 12> out {};
    for (size_t i = 0; i < out.size(); ++i) out[i] = (double) harmonics[i].load (std::memory_order_relaxed);
    return out;
}

//==============================================================================
void FantomineAudioProcessor::applyValues (float glide, float range, float tone, float vib, float speed,
                                           float blend, int octave, int pedalMode)
{
    applyingPreset.store (true);
    setParam ("glide", glide);   setParam ("range", range);
    setParam ("tone", tone);     setParam ("vibrato", vib);
    setParam ("speed", speed);   setParam ("blend", blend);
    setParam ("octave", (float) (octave + 1));
    setParam ("pedalMode", (float) pedalMode);
    applyingPreset.store (false);
    presetDirty.store (false);
}

int FantomineAudioProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void FantomineAudioProcessor::setCurrentProgram (int index)
{
    if (juce::isPositiveAndBelow (index, getNumPrograms()))
        loadFactoryPreset (index);
}

const juce::String FantomineAudioProcessor::getProgramName (int index)
{
    if (juce::isPositiveAndBelow (index, getNumPrograms()))
        return getFactoryPresets()[(size_t) index].name;
    return {};
}

void FantomineAudioProcessor::loadFactoryPreset (int index)
{
    const auto& p = getFactoryPresets()[(size_t) index];
    applyValues (p.glide, p.range, p.tone, p.vibrato, p.speed, p.blend, p.octave, p.pedalMode);
    currentProgram = index;
    currentPresetName = p.name;
}

//==============================================================================
juce::File FantomineAudioProcessor::getUserPresetFile() const
{
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    base = base.getChildFile ("Application Support");   // sur macOS, userApplicationDataDirectory = ~/Library
   #endif
    return base.getChildFile (nhd::folderName()).getChildFile ("Fantomine").getChildFile ("UserPresets.xml");
}

void FantomineAudioProcessor::loadUserPresetsFromDisk()
{
    const auto f = getUserPresetFile();
    if (f.existsAsFile())
        if (auto xml = juce::XmlDocument::parse (f))
            userPresets = juce::ValueTree::fromXml (*xml);
    if (! userPresets.isValid() || ! userPresets.hasType ("UserPresets"))
        userPresets = juce::ValueTree ("UserPresets");
}

void FantomineAudioProcessor::saveUserPresetsToDisk()
{
    const auto f = getUserPresetFile();
    f.getParentDirectory().createDirectory();
    if (auto xml = userPresets.createXml())
        xml->writeTo (f);
}

bool FantomineAudioProcessor::isUserSlotUsed (int slot) const
{
    return userPresets.getChildWithProperty ("slot", slot).isValid();
}

juce::String FantomineAudioProcessor::getUserSlotName (int slot) const
{
    auto c = userPresets.getChildWithProperty ("slot", slot);
    return c.isValid() ? c.getProperty ("name").toString() : juce::String();
}

void FantomineAudioProcessor::saveUserPreset (int slot)
{
    auto existing = userPresets.getChildWithProperty ("slot", slot);
    if (existing.isValid()) userPresets.removeChild (existing, nullptr);

    juce::ValueTree t ("Preset");
    t.setProperty ("slot", slot, nullptr);
    t.setProperty ("name", "User " + juce::String (slot), nullptr);
    for (auto& id : kParamIds)
        t.setProperty (id, apvts.getRawParameterValue (id)->load(), nullptr);
    userPresets.appendChild (t, nullptr);
    saveUserPresetsToDisk();
    currentPresetName = "User " + juce::String (slot);
    presetDirty.store (false);
}

bool FantomineAudioProcessor::loadUserPreset (int slot)
{
    auto t = userPresets.getChildWithProperty ("slot", slot);
    if (! t.isValid()) return false;
    applyingPreset.store (true);
    for (auto& id : kParamIds)
        if (t.hasProperty (id))
            setParam (id.toRawUTF8(), (float) t.getProperty (id));
    applyingPreset.store (false);
    presetDirty.store (false);
    currentPresetName = t.getProperty ("name").toString();
    return true;
}

//==============================================================================
void FantomineAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("version", kStateVersion, nullptr);
    for (int t = 0; t < kNumTargets; ++t)
        state.setProperty ("cc" + juce::String (t), targetCC[(size_t) t].load(), nullptr);
    state.setProperty ("shiftActive", shiftActive.load(), nullptr);
    state.setProperty ("footswitchCC", footswitchCC.load(), nullptr);
    state.setProperty ("uiScaleIdx", uiScaleIdx.load(), nullptr);
    state.setProperty ("uiHeight", uiHeight.load(), nullptr);
    state.setProperty ("midiFsLatching", midiFsLatching.load(), nullptr);
    for (int i = 0; i < 2; ++i)
    {
        state.setProperty ("pedalMin" + juce::String (i), pedalMin[i].load(), nullptr);
        state.setProperty ("pedalMax" + juce::String (i), pedalMax[i].load(), nullptr);
    }
    state.setProperty ("presetName", currentPresetName, nullptr);
    state.setProperty ("program", currentProgram, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void FantomineAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        auto state = juce::ValueTree::fromXml (*xml);
        if (! state.hasType (apvts.state.getType())) return;
        learnTarget.store (-1);
        for (int t = 0; t < kNumTargets; ++t)      // cc5..cc8 absents des projets < 1.3 : non assignés
            targetCC[(size_t) t].store (juce::jlimit (-1, 127, (int) state.getProperty ("cc" + juce::String (t), -1)));
        if (state.hasProperty ("expressionCC"))                       // projets de la première version
            targetCC[kPitch].store ((int) state.getProperty ("expressionCC"));
        footswitchCC.store ((int) state.getProperty ("footswitchCC", -1));

        // v1.4.1 : plus aucun CC par défaut. Un projet qui contient exactement l'ancienne table d'usine
        // (PITCH = CC 11, rien d'autre) n'a jamais été modifié : on la vide. Sinon on garde tel quel.
        bool factory = targetCC[kPitch].load() == 11 && footswitchCC.load() < 0;
        for (int t = 0; t < kNumTargets; ++t)
            if (t != kPitch && targetCC[(size_t) t].load() >= 0) factory = false;
        if (factory) targetCC[kPitch].store (-1);
        uiHeight.store ((int) state.getProperty ("uiHeight", -1));
        uiHeight.store (0);   // NINEHANDS_SIZE_SESSION : la fenetre rouvre a la taille par defaut du plugin (taille de l'instance gardee pendant la session seulement)
        midiFsLatching.store ((bool) state.getProperty ("midiFsLatching", false));
        for (int i = 0; i < 2; ++i)
        {
            pedalMin[i].store (juce::jlimit (0.0f, 1.0f, (float) (double) state.getProperty ("pedalMin" + juce::String (i), 1.0)));
            pedalMax[i].store (juce::jlimit (0.0f, 1.0f, (float) (double) state.getProperty ("pedalMax" + juce::String (i), 0.0)));
        }
        {
            // v2.1 : taille du menu (uiScaleIdx) ; projet plus ancien : sa hauteur si c'est une des trois tailles du menu
            int idx = -1;
            const int hs[3] = { 495, 557, 743 };
            for (int i = 0; i < 3; ++i) if (uiHeight.load() > 0 && std::abs (uiHeight.load() - hs[i]) <= 2) idx = i;
            uiScaleIdx.store (juce::jlimit (-1, 2, state.hasProperty ("midiFsLatching") ? (int) state.getProperty ("uiScaleIdx", -1) : idx));
            uiScaleIdx.store (-1);   // NINEHANDS_SIZE_SESSION : la fenetre rouvre a la taille par defaut du plugin (taille de l'instance gardee pendant la session seulement)
        }
        currentPresetName = state.getProperty ("presetName", "Classic Theremin").toString();
        currentProgram = (int) state.getProperty ("program", 0);
        const bool wa = (bool) state.getProperty ("shiftActive", false);
        apvts.replaceState (state);
        shiftActive.store (wa);
        expressionValue.store (apvts.getRawParameterValue ("expression")->load());
    }
}

//==============================================================================
juce::AudioProcessorEditor* FantomineAudioProcessor::createEditor()
{
    return new FantomineAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new FantomineAudioProcessor();
}
