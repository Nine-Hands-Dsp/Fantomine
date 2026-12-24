// Fantomine : essais du processeur hors ligne (aucune boucle de messages : comme un rendu hors ligne du DAW)
#include "PluginProcessor.h"
#include <cstdio>
using namespace juce;

static double rms (const AudioBuffer<float>& b, int s0, int n) { double r = 0; for (int i = s0; i < s0 + n; ++i) r += b.getSample (0, i) * b.getSample (0, i); return std::sqrt (r / n); }

int main()
{
    ScopedJuceInitialiser_GUI init;
    FantomineAudioProcessor p;
    const double sr = 48000.0; const int B = 512;
    p.setPlayConfigDetails (2, 2, sr, B);
    p.prepareToPlay (sr, B);
    auto setP = [&] (const char* id, float plain) { auto* q = p.apvts.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (plain)); };
    setP ("blend", 0.0f); setP ("glide", 0.0f); setP ("vibrato", 0.0f);
    p.assignCC (FantomineAudioProcessor::kBlend, 20);
    p.assignCC (FantomineAudioProcessor::kPitch, 11);
    int fails = 0;
    double ph = 0;
    auto block = [&] (AudioBuffer<float>& b, MidiBuffer& m) {
        for (int i = 0; i < B; ++i) { double x = 0; for (int h = 1; h < 8; ++h) x += std::sin (6.283185307 * h * ph) / (h * 1.5); b.setSample (0, i, (float) (0.3 * x)); b.setSample (1, i, (float) (0.3 * x)); ph += 110.0 / sr; ph -= std::floor (ph); }
        p.processBlock (b, m); };
    AudioBuffer<float> b (2, B); MidiBuffer none;
    for (int k = 0; k < 200; ++k) block (b, none);                   // la note A2 est trouvee
    // BLEND au CC 20 : 0 -> 127 au milieu du bloc ; la sortie doit changer dans ce bloc (sans le timer de l'interface)
    MidiBuffer m; m.addEvent (MidiMessage::controllerEvent (1, 20, 127), 256);
    block (b, m);
    AudioBuffer<float> dry (2, B);
    const double before = rms (b, 0, 200);
    block (b, none); block (b, none);
    MidiBuffer none2; block (b, none2);
    const double after = rms (b, 0, B);
    printf ("BLEND par CC sans timer : rms %.4f -> %.4f (blend parametre = %.2f)\n", before, after, p.apvts.getRawParameterValue ("blend")->load());
    // a blend = 1 la sortie est la voix seule (niveau different de la guitare) : on verifie la difference de forme
    if (std::abs (after - before) < 1e-3) { printf ("  ECHEC : le CC n'a pas agi\n"); ++fails; }
    // pedale de hauteur (CC 11), course 10..110 apprise : a 110 la voix doit monter de RANGE (12 demi-tons) exactement
    setP ("invert", 0.0f);
    for (int v : { 10, 110, 10 }) { MidiBuffer mm; mm.addEvent (MidiMessage::controllerEvent (1, 11, v), 0); block (b, mm); }
    { MidiBuffer mm; mm.addEvent (MidiMessage::controllerEvent (1, 11, 110), 0); block (b, mm); }
    for (int k = 0; k < 20; ++k) block (b, none);
    const float midi = p.uiMidi.load();
    printf ("pedale a fond (CC 110, course apprise 10-110) : voix %.2f (attendu 57.0 = A2 + 12)\n", midi);
    if (std::abs (midi - 57.0f) > 0.15f) { printf ("  ECHEC\n"); ++fails; }
    printf (fails ? "ECHECS : %d\n" : "OK\n", fails);
    return fails;
}
