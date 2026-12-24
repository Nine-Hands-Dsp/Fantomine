// Fantomine (NINE HANDS | DSP) — moteur DSP de la voix thérémine.
// Indépendant de JUCE pour pouvoir être testé hors ligne.
// Chaîne : entrée guitare mono -> suivi de hauteur continu (PitchTracker.h : coups de médiator multibandes,
// NSDF, tenue de la note, suivi des tirés et du vibrato jusque dans la fin de la note) -> note cible (+ octave + pédale)
// -> glide (portamento en domaine logarithmique) -> vibrato humanisé
// -> oscillateur additif sans repliement (timbre PURE..REED)
// -> formant "voix" -> enveloppe suivie sur la guitare -> mélange.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include <algorithm>
#include "PitchTracker.h"

namespace fantomine
{

constexpr double kPi  = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

inline double midiToHz (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }
inline double hzToMidi (double f) { return 69.0 + 12.0 * std::log2 (f / 440.0); }

//==============================================================================
// Biquad (RBJ), simple précision suffisante ici mais calculs en double.
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    void reset() { z1 = z2 = 0; }

    void setLowpass (double sr, double f, double q)
    {
        const double w = kTwoPi * f / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        const double a0 = 1.0 + al;
        b0 = (1.0 - c) * 0.5 / a0; b1 = (1.0 - c) / a0; b2 = b0;
        a1 = -2.0 * c / a0; a2 = (1.0 - al) / a0;
    }
    void setHighpass (double sr, double f, double q)
    {
        const double w = kTwoPi * f / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        const double a0 = 1.0 + al;
        b0 = (1.0 + c) * 0.5 / a0; b1 = -(1.0 + c) / a0; b2 = b0;
        a1 = -2.0 * c / a0; a2 = (1.0 - al) / a0;
    }
    void setPeak (double sr, double f, double q, double gainDb)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = kTwoPi * f / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        const double a0 = 1.0 + al / A;
        b0 = (1.0 + al * A) / a0; b1 = -2.0 * c / a0; b2 = (1.0 - al * A) / a0;
        a1 = -2.0 * c / a0; a2 = (1.0 - al / A) / a0;
    }
    inline double process (double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

//==============================================================================
// Mouvement de pédale sans paliers : rampe linéaire vers chaque nouvelle valeur sur l'intervalle mesuré entre deux
// messages (4 à 50 ms), puis lissage à 2 pôles (7 ms).
class GestureSmoother
{
public:
    void prepare (double sampleRate) { sr = sampleRate; k = 1.0 - std::exp (-1.0 / (0.007 * sr)); snap (goal); }
    void snap (double v) { goal = ramp = z1 = z2 = v; step = 0.0; left = 0; since = 1 << 28; }
    void set (double v)
    {
        if (v == goal) return;
        left = (int) std::clamp ((double) since, 0.004 * sr, 0.05 * sr);
        goal = v; step = (goal - ramp) / (double) left; since = 0;
    }
    double next()
    {
        if (since < (1 << 28)) ++since;
        if (left > 0) { ramp += step; if (--left == 0) ramp = goal; }
        z1 += (ramp - z1) * k; z2 += (z1 - z2) * k;
        return z2;
    }
private:
    double sr = 48000.0, goal = 0, ramp = 0, step = 0, z1 = 0, z2 = 0, k = 1;
    int left = 0, since = 1 << 28;
};

//==============================================================================
// Petit générateur pseudo-aléatoire (xorshift), sans allocation.
struct Rng
{
    uint32_t s = 0x9E3779B9u;
    inline double next()   // [-1, 1]
    {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return (double) s / 2147483648.0 - 1.0;
    }
};

//==============================================================================
struct Params
{
    float glide      = 0.35f;  // 0 = collé, 1 = très lent
    float rangeSemis = 12.0f;  // amplitude de la pédale (1..24 demi-tons)
    float tone       = 0.35f;  // 0 = sinus pur, 1 = anche / nasal
    float vibrato    = 0.25f;  // profondeur
    float speed      = 0.45f;  // vitesse du vibrato
    float blend      = 0.70f;  // 0 = guitare seule, 1 = voix seule
    float octaveSemis = 0.0f;  // décalage d'octave en demi-tons, continu
    int   pedalMode  = 0;      // 0 = UP, 1 = DOWN, 2 = BIPOLAR (centre = neutre)
    float expression = 0.0f;   // position pédale 0..1
    bool  hold       = false;  // fige la note et le niveau
};

//==============================================================================
class TheremEngine
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        tracker.prepare (sampleRate);

        voiceHP.setHighpass (sr, 26.0, 0.707);
        voiceLP.setLowpass (sr, std::min (9000.0, sr * 0.45), 0.707);
        formant.setPeak (sr, 1150.0, 1.1, 0.0);
        voiceHP.reset(); voiceLP.reset(); formant.reset();

        phase = 0.0;
        curMidi = 57.0; targetMidi = 57.0; haveNote = false;
        env = 0.0; voiceAmp = 0.0; heldAmp = 0.0;
        expSmooth = 0.0; vibPhase = 0.0; gExp.prepare (sr); gOct.prepare (sr); gExp.snap (0.0); gOct.snap (0.0); vibDepthRamp = 0.0;
        driftA = driftB = 0.0; rateJit = 0.0; depthJit = 0.0;
        lastTone = -1.0f;
        for (auto& h : harmAmp) h = 0.0;
        updateTone (0.35f);

        envAtt = std::exp (-1.0 / (0.003 * sr));
        envRel = std::exp (-1.0 / (0.180 * sr));
        ampAtt = std::exp (-1.0 / (0.012 * sr));
        ampRel = std::exp (-1.0 / (0.140 * sr));
        blendSm = 0.7; blendCoef = std::exp (-1.0 / (0.02 * sr));
        vibSm = 0.0; vibCoef = std::exp (-1.0 / (0.03 * sr));
        notePeak = 0.0; noiseFloor = 1.0e-4; gateDb = -54.0f; gateTick = 0; quietSamples = 0;
        pitchSm = 57.0; pitchK = 1.0 - std::exp (-1.0 / (0.003 * sr));
        floorC = std::exp (-1.0 / (2.0 * sr));
        envLag = 0.0; lagC = std::exp (-1.0 / (0.25 * sr));
        candSince = 1 << 30; candPeak = 0.0;
        warmup = (int) (1.0 * sr);                 // 1 s pour mesurer le bruit de fond avant d'accepter un swell
        peakWindow = (int) (0.050 * sr);           // crête mesurée sur les 50 ms après l'attaque
    }

    // Traite un bloc mono (entrée guitare -> sortie mélangée).
    void process (const float* in, float* out, int numSamples, const Params& p)
    {
        if (std::abs (p.tone - lastTone) > 1.0e-6f) updateTone (p.tone);

        // glide : constante de temps de 2 ms à 700 ms (courbe exponentielle)
        const double glideTime = 0.002 * std::pow (350.0, (double) p.glide);
        const double glideCoef = std::exp (-1.0 / (glideTime * sr));

        const double vibRate   = 3.0 * std::pow (3.0, (double) p.speed);       // 3..9 Hz
        const double vibDepth  = 0.65 * std::pow ((double) p.vibrato, 1.4);     // jusqu'à ±0.65 demi-ton
        const double blendTgt  = p.blend;

        double bendTarget;
        switch (p.pedalMode)
        {
            case 1:  bendTarget = -p.expression * p.rangeSemis; break;               // DOWN
            case 2:  bendTarget = (p.expression * 2.0 - 1.0) * p.rangeSemis; break;  // BIPOLAR
            default: bendTarget =  p.expression * p.rangeSemis; break;               // UP
        }

        gExp.set (bendTarget);
        gOct.set ((double) p.octaveSemis);

        for (int i = 0; i < numSamples; ++i)
        {
            const double x = in[i];

            // --- suivi d'enveloppe de la guitare (antenne de volume) ---
            const double ax = std::abs (x);
            env = ax > env ? envAtt * env + (1.0 - envAtt) * ax
                           : envRel * env + (1.0 - envRel) * ax;

            // --- détection de hauteur ---
            // --- crête de la note en cours (sert à ignorer la fin de note et le ronflement) ---
            if (warmup > 0) --warmup;
            // attaque candidate : on mesure sa crête pendant 50 ms, puis on la valide seulement
            // si elle dépasse franchement le bruit de fond (le clic d'une corde étouffée ne compte pas)
            if (candSince < peakWindow)
            {
                candPeak = std::max (candPeak, env);
                // trémolo au médiator : chaque coup relance la crête sans couper la voix
                if (++candSince == peakWindow && candPeak > 8.0 * noiseFloor + 0.002) notePeak = candPeak;
            }
            // plancher de bruit (ronflement, souffle) : suit l'enveloppe vers le bas tout de suite,
            // remonte lentement seulement quand aucune note ne sonne vraiment
            const bool noteActive = haveNote && env > 0.03 * notePeak;
            if (env < noiseFloor) noiseFloor = env;
            else if (! noteActive) noiseFloor = floorC * noiseFloor + (1.0 - floorC) * env;
            envLag = lagC * envLag + (1.0 - lagC) * env;
            if (haveNote && candSince >= peakWindow && env > notePeak) notePeak = env;   // crête réelle de la note (swell compris)      // enveloppe « en retard » : sert à repérer un swell qui monte

            // seuil de détection : 8 dB au-dessus du bruit de fond de la guitare (souffle, ronflette), entre -66 et -44 dBFS
            if (++gateTick >= 256)
            {
                gateTick = 0;
                gateDb = (float) std::clamp (20.0 * std::log10 (std::max (noiseFloor, 1.0e-7)) + 8.0, -66.0, -44.0);
            }
            // une note qui sonne encore dans la voix reste suivie jusque dans sa fin (tirés, vibrato, tige)
            const bool sustainListen = haveNote && voiceAmp > 0.015 && ! p.hold;
            const int ev = tracker.process ((float) x, gateDb, sustainListen);
            if (tracker.pickedNow()) { candSince = 0; candPeak = env; }

            if (ev != PitchTracker::None && ! p.hold && tracker.hasPitch())
            {
                const double m = tracker.midi();
                if (ev == PitchTracker::Moved || ev == PitchTracker::SameNote)
                {
                    // tiré, vibrato, tige ou même note rejouée (trémolo au médiator) : la voix suit tout de suite,
                    // sans glide, sans relancer son vibrato ni son attaque
                    if (! haveNote) { curMidi = targetMidi = m; haveNote = true; gestureReset (m); }
                    else
                    {
                        // filtre position + vitesse : suit la main sans traîner, puis compense le retard de la mesure
                        const double dt = std::max (1.0e-3, gestAge);
                        const double r = (double) tracker.rawMidi() - (gestPos + gestSlope * dt);
                        gestPos += gestSlope * dt + 0.55 * r;
                        gestSlope = std::clamp (gestSlope + 0.22 * r / dt, -160.0, 160.0);
                        // même note rejouée : la position mesurée fait foi, sans élan
                        if (ev == PitchTracker::SameNote) { gestPos = m; gestSlope *= 0.5; }
                        gestAge = 0.0;
                    }
                }
                else
                {
                    // nouvelle note (coup de médiator, hammer-on, pull-off, glissé) : GLIDE
                    if (! haveNote) curMidi = m;                         // première note : pas de glissando depuis nulle part
                    else if (std::abs (m - targetMidi) > 0.6) vibDepthRamp = 0.0;   // le vibrato repart doucement
                    targetMidi = m;
                    haveNote = true;
                    gestureReset (m);
                    if (ev == PitchTracker::NewLegato && notePeak < env) notePeak = env;
                }
                quietSamples = 0;
            }
            // longue pause : la prochaine note repart sans référence (attaque douce au volume comprise)
            if (! p.hold && voiceAmp < 0.002 && env < 2.0 * noiseFloor + 1.0e-4) { if (++quietSamples == (int) (0.5 * sr)) tracker.forget(); }
            else if (voiceAmp >= 0.002) quietSamples = 0;

            // --- niveau de la voix ---
            double ampTarget;
            if (p.hold)
            {
                if (! wasHold) heldAmp = std::max (voiceAmp, 0.25);
                ampTarget = heldAmp;
            }
            else
            {
                // compression douce de l'enveloppe : jeu dynamique mais voix chantante
                const double e = std::max (0.0, env - 0.0015);
                ampTarget = haveNote ? std::min (1.0, std::pow (e * 6.0, 0.6)) : 0.0;
                // la voix s'éteint quand la note est retombée à -34 dB sous son attaque
                // (sinon le bruit / ronflement de la guitare la maintient en vie)
                const double rel = env / std::max (notePeak, 1.0e-6);
                ampTarget *= std::clamp ((rel - 0.02) / 0.03, 0.0, 1.0);
                // et jamais au niveau du bruit de fond
                ampTarget *= std::clamp ((env / std::max (noiseFloor, 1.0e-7) - 2.0) / 2.0, 0.0, 1.0);
            }
            wasHold = p.hold;
            voiceAmp = ampTarget > voiceAmp ? ampAtt * voiceAmp + (1.0 - ampAtt) * ampTarget
                                            : ampRel * voiceAmp + (1.0 - ampRel) * ampTarget;

            // --- geste de la main (tiré, vibrato, tige) : avance de la mesure sur la main, sans dépasser 1 demi-ton ---
            if (haveNote && ! p.hold)
            {
                gestAge += 1.0 / sr;
                const double mv = std::clamp ((std::abs (gestSlope) - 2.5) / 5.0, 0.0, 1.0);
                gestMotion = std::max (mv, gestMotion - 1.0 / (0.12 * sr));
                const double lead = std::clamp (gestSlope * std::min (gestAge + kGestLead, 0.030), -1.0, 1.0);
                const double est = gestPos + lead * gestMotion;
                const double d = est - gestOut;
                gestOut = est;
                curMidi += d; targetMidi += d;
            }

            // --- hauteur : note + octave + pédale, puis glide ---
            expSmooth = gExp.next();
            // le glide suit la note jouée ; l'octave a son propre lissage rapide
            curMidi = glideCoef * curMidi + (1.0 - glideCoef) * targetMidi;
            octSm   = gOct.next();

            // --- vibrato humanisé (vitesse et profondeur qui respirent) ---
            rateJit  = 0.9995 * rateJit  + 0.025 * rng.next();
            depthJit = 0.9997 * depthJit + 0.02  * rng.next();
            vibDepthRamp = std::min (1.0, vibDepthRamp + 1.0 / (0.35 * sr));
            vibPhase += vibRate * (1.0 + 0.08 * rateJit) / sr;
            if (vibPhase >= 1.0) vibPhase -= 1.0;
            vibSm = vibCoef * vibSm + (1.0 - vibCoef) * vibDepth;
            const double vib = vibSm * vibDepthRamp * (1.0 + 0.25 * depthJit) * std::sin (kTwoPi * vibPhase);

            // dérive lente type oscillateurs hétérodynes (quelques cents)
            driftA = 0.99995 * driftA + 0.00005 * rng.next();
            driftB = 0.9995  * driftB + 0.0005  * driftA;
            const double drift = driftB * 10.0;   // ~±3 cents

            pitchSm += (curMidi - pitchSm) * pitchK;         // pas de marches de 4 ms pendant un tiré
            const double m  = pitchSm + octSm + expSmooth + vib + drift;
            const double hz = std::clamp (midiToHz (m), 20.0, sr * 0.45);

            // --- oscillateur additif sans repliement ---
            phase += hz / sr;
            if (phase >= 1.0) phase -= std::floor (phase);
            const double th = kTwoPi * phase;
            const double s1 = std::sin (th), c1 = std::cos (th);
            double sk = s1, skm1 = 0.0, osc = harmAmp[0] * s1;
            const double twoC = 2.0 * c1;
            const int maxH = std::min (kNumHarm, (int) ((sr * 0.45) / hz));
            for (int k = 1; k < maxH; ++k)
            {
                const double sn = twoC * sk - skm1;   // sin((k+1)θ)
                skm1 = sk; sk = sn;
                osc += harmAmp[(size_t) k] * sn;
            }
            osc *= harmNorm;

            double v = formant.process (osc);
            v = voiceLP.process (voiceHP.process (v));
            v *= voiceAmp;
            lastVoice = (float) v;

            // --- mélange à puissance constante ---
            blendSm = blendCoef * blendSm + (1.0 - blendCoef) * blendTgt;
            const double gd = std::cos (blendSm * kPi * 0.5);
            const double gv = std::sin (blendSm * kPi * 0.5) * 0.75;
            out[i] = (float) (x * gd + v * gv);
        }

        displayMidi  = pitchSm + octSm + expSmooth;
        displayAmp   = voiceAmp;
        noteDetected = haveNote && voiceAmp > 0.01;
    }

    void gestureReset (double m) { gestPos = gestOut = m; gestSlope = 0.0; gestAge = 0.0; gestMotion = 0.0; }

    // infos pour l'interface
    double displayMidi = 57.0, displayAmp = 0.0;
    bool   noteDetected = false;
    float  lastVoice = 0.0f;
    const std::array<double, 12>& getHarmonics() const { return harmAmp; }

private:
    static constexpr int kNumHarm = 12;

    void updateTone (float t)
    {
        lastTone = t;
        // pente spectrale : 1/k^p, p de 3.6 (quasi sinus) à 1.15 (anche)
        const double p = 3.6 - 2.45 * t;
        double sum = 0.0;
        for (int k = 0; k < kNumHarm; ++k)
        {
            const double n = k + 1.0;
            double a = 1.0 / std::pow (n, p);
            // léger déséquilibre pair/impair : caractère "hétérodyne"
            if ((k + 1) % 2 == 0) a *= 0.75 + 0.35 * t;
            if (k > 0) a *= std::min (1.0, 0.15 + 1.6 * t);   // en position PURE, presque rien au-delà du fondamental
            harmAmp[(size_t) k] = a;
            sum += a;
        }
        harmNorm = 1.0 / std::max (1.0, sum * 0.85);
        formant.setPeak (sr, 1150.0, 1.1, 9.0 * t);            // formant "voix" croissant avec TONE
    }

    double sr = 48000.0;
    PitchTracker tracker;
    Biquad voiceHP, voiceLP, formant;
    std::array<double, kNumHarm> harmAmp {};
    double harmNorm = 1.0;
    float lastTone = -1.0f;

    double phase = 0.0, curMidi = 57.0, targetMidi = 57.0;
    bool haveNote = false, wasHold = false;
    int peakWindow = 2400, gateTick = 0, quietSamples = 0;
    float gateDb = -54.0f;
    double pitchSm = 57.0, pitchK = 0.004;
    static constexpr double kGestLead = 0.006;           // avance donnee a la mesure pendant un geste (s)
    double gestPos = 57.0, gestOut = 57.0, gestSlope = 0.0, gestAge = 0.0, gestMotion = 0.0;
    double notePeak = 0.0, noiseFloor = 1.0, floorC = 0.0, envLag = 0.0, lagC = 0.0, candPeak = 0.0;
    int candSince = 1 << 30, warmup = 0;
    double env = 0.0, voiceAmp = 0.0, heldAmp = 0.0;
    double envAtt = 0, envRel = 0, ampAtt = 0, ampRel = 0;
    double expSmooth = 0.0, expCoef = 0.0, octSm = 0.0, octCoef = 0.0, vibSm = 0.0, vibCoef = 0.0;
    double vibPhase = 0.0, vibDepthRamp = 0.0, rateJit = 0.0, depthJit = 0.0;
    double driftA = 0.0, driftB = 0.0;
    GestureSmoother gExp, gOct;                         // pédale de hauteur, octave (levier ou pédale)
    double blendSm = 0.7, blendCoef = 0.0;
    Rng rng;
};

} // namespace fantomine
