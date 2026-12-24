// =============================================================================
//  Fantomine (NINE HANDS | DSP) - suivi de hauteur continu, monophonique, sans saut
//  Repris du detecteur d'Omi (McLeod / NSDF, attaques multibandes, tenue d'octave), adapte a la voix de Fantomine :
//  la hauteur suivie est continue (bends, vibrato, slides), jamais arrondie a la note.
//   1. passe-haut 18 Hz, passe-bas 6e ordre a 1,4 kHz, decimation vers 8-9 kHz ;
//   2. NSDF avec une fenetre propre a chaque decalage : reponse rapide dans l'aigu, fenetre suffisante dans le grave
//      (cordes de 7 et 8 cordes) ; apres un coup de mediator, seule la partie qui suit le coup est analysee ;
//   3. la justesse vient d'une mesure sur plusieurs periodes (quelques centiemes de demi-ton) ;
//   4. tant que la note tenue sonne encore dans le signal, une harmonique, une sous-harmonique ou une autre corde
//      qui vibre par sympathie ne peut pas prendre sa place ;
//   5. une nouvelle note doit etre confirmee : 2 mesures apres un coup de mediator, ~32 ms sans coup (hammer-on,
//      pull-off, slide), le double pour une octave ou une quinte ; rien ne change pendant qu'une note s'eteint ;
//   6. une mesure ratee, un bruit de main ou une corde etouffee ne change jamais la hauteur.
//  Aucune allocation, aucun verrou. Aucune dependance JUCE.
// =============================================================================
#pragma once

#include <cmath>
#include <cstring>
#include <algorithm>
#include <iterator>

namespace fantomine
{
struct TrackBiquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set (double fs, double fc, double q, bool lp)
    {
        const double w = 6.283185307179586 * fc / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q), a0 = 1.0 + al;
        if (lp) { b0 = (float) ((1 - c) / 2 / a0); b1 = (float) ((1 - c) / a0); }
        else    { b0 = (float) ((1 + c) / 2 / a0); b1 = (float) (-(1 + c) / a0); }
        b2 = b0; a1 = (float) (-2 * c / a0); a2 = (float) ((1 - al) / a0);
    }
    void reset() { z1 = z2 = 0; }
    inline float process (float x)
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// Coup de mediator : plusieurs bandes montent a la fois au-dessus de leur maximum recent, meme sur une corde qui sonne encore.
struct PickDetector
{
    static constexpr int bands = 7, histLen = 40, gap = 4, memory = 30;      // ms
    struct Band
    {
        float b0 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        inline float process (float x) { const float y = b0 * x + z1; z1 = -a1 * y + z2; z2 = -b0 * x - a2 * y; return y; }
    };

    void prepare (double sampleRate)
    {
        fs = (float) sampleRate; blockLen = std::max (1, (int) (0.001f * fs)); coef = 1.0f - std::exp (-1.0f / (0.0025f * fs));
        static const float fc[bands] = { 110.0f, 220.0f, 440.0f, 880.0f, 1760.0f, 3500.0f, 6500.0f };
        for (int i = 0; i < bands; ++i)
        {
            const double w = 6.283185307179586 * fc[i] / fs, al = std::sin (w) / 2.4, a0 = 1.0 + al;
            band[i].b0 = (float) (al / a0); band[i].a1 = (float) (-2.0 * std::cos (w) / a0); band[i].a2 = (float) ((1.0 - al) / a0);
        }
        reset();
    }
    void reset()
    {
        for (int i = 0; i < bands; ++i)
        {
            band[i].z1 = band[i].z2 = energy[i] = block[i] = 0.0f;
            std::fill (std::begin (hist[i]), std::end (hist[i]), 0.0f);
        }
        count = 0; pos = 0; age = 1 << 20; armed = true;
    }
    bool process (float x)
    {
        for (int i = 0; i < bands; ++i)
        {
            const float y = band[i].process (x);
            energy[i] += (y * y - energy[i]) * coef;
            block[i] = std::max (block[i], energy[i]);
        }
        if (age < (1 << 28)) ++age;
        if (++count < blockLen) return false;
        count = 0; pos = (pos + 1) % histLen;
        float sum = 0.0f;
        for (int i = 0; i < bands; ++i)
        {
            hist[i][pos] = block[i]; block[i] = energy[i];
            if (i < 2) continue;                                     // les deux bandes graves fluctuent avec la periode
            float mx = 0.0f;
            for (int k = gap; k < gap + memory; ++k) mx = std::max (mx, hist[i][(pos - k + histLen) % histLen]);
            sum += std::clamp (std::log10 ((hist[i][pos] + 5.0e-6f) / (mx + 5.0e-6f)), 0.0f, 1.2f);
        }
        const float score = sum / (float) (bands - 2);
        if (score < 0.6f * threshold) armed = true;
        if (armed && score > threshold && age > (int) (0.045f * fs)) { armed = false; age = 0; return true; }
        return false;
    }
private:
    static constexpr float threshold = 0.12f;
    Band band[bands]; float energy[bands] {}, block[bands] {}, hist[bands][histLen] {};
    float fs = 48000.0f, coef = 0.0f; int blockLen = 48, count = 0, pos = 0, age = 1 << 20; bool armed = true;
};

class PitchTracker
{
public:
    enum Event { None = 0, Moved, SameNote, NewPicked, NewLegato };          // resultat d'une analyse
    static constexpr double kLowestHz = 31.5, kHighestHz = 1450.0;            // du Do1 (accordages tres graves) a environ Fa6

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        decim = std::max (1, (int) std::floor (fs / 8000.0));
        fsd = fs / decim;
        picks.prepare (fs);
        hp.set (fs, 18.0, 0.707, false); hfHp.set (fs, 1800.0, 0.707, false);
        const double qs[3] = { 0.5176, 0.7071, 1.9319 };                      // Butterworth 6e ordre
        for (int i = 0; i < 3; ++i) lp[i].set (fs, 1400.0, qs[i], true);
        tauMin = std::max (2, (int) std::floor (fsd / kHighestHz));
        tauMax = std::min (maxLag - 2, (int) std::ceil (fsd / kLowestHz));
        wMin = (int) (0.012 * fsd);
        relCoef = std::exp (-1.0f / (0.060f * (float) fs));
        fastCoef = std::exp (-1.0f / (0.004f * (float) fs));
        hfCoef = 1.0f - std::exp (-1.0f / (0.0015f * (float) fs));
        hfLen = std::max (1, (int) (0.0025 * fs));
        reset();
    }

    void reset()
    {
        picks.reset(); hp.reset(); hfHp.reset(); for (auto& f : lp) f.reset();
        std::memset (ring, 0, sizeof (ring)); std::memset (ringQ, 0, sizeof (ringQ));
        for (auto& f : qHp) f.reset();
        qMidi = 1000.0f;
        std::fill (std::begin (hfHist), std::end (hfHist), 0.0f);
        std::fill (std::begin (enHist), std::end (enHist), 0.0f);
        std::fill (std::begin (envHist), std::end (envHist), -120.0f);
        hfE = hfBlock = hfPrev = enPrev = enBlock = fastE = env = 0.0f;
        hfCount = decCount = hopCount = writePos = envPos = 0;
        sinceOnsetDec = 1 << 24; onsetAge = 1 << 20;
        have = false; pick = false; justPicked = false; held = lastRaw = 0.0f; clarity = 0.0f;
        candCount = 0; candMidi = -1.0f; lastTau = 0.0f; noteAge = 1 << 20; peakDb = -120.0f; gateLow = 1 << 20;
    }

    // coupe tout ce qui est sous la note tenue (ronflette 50 Hz, bruits de main)
    void setQuietFilter()
    {
        qMidi = held;
        const double fc = 0.62 * 440.0 * std::pow (2.0, (held - 69.0) / 12.0);
        qHp[0].set (fsd, fc, 0.541, false); qHp[1].set (fsd, fc, 1.307, false);
    }

    // la note en cours est oubliee (silence, corde etouffee) : la prochaine attaque repart sans reference
    void forget() { have = false; candCount = 0; }

    // un echantillon ; gateDb : seuil SENS ; lowListen : la vraie corde est presque muette mais le son est entretenu
    // (seuls les mouvements continus sont alors suivis)
    Event process (float in, float gateDb, bool lowListen)
    {
        const float a = std::fabs (in);
        env = a > env ? a : env * relCoef;
        fastE = fastE * fastCoef + in * in * (1.0f - fastCoef);
        const float h = hfHp.process (in);
        hfE += (h * h - hfE) * hfCoef;
        hfBlock = std::max (hfBlock, hfE); enBlock = std::max (enBlock, fastE);
        if (++hfCount >= hfLen)
        {
            hfCount = 0;
            for (int k = recent + 1; k > 0; --k) { hfHist[k] = hfHist[k - 1]; enHist[k] = enHist[k - 1]; }
            hfHist[0] = hfBlock; hfBlock = hfE; enHist[0] = enBlock; enBlock = fastE;
            hfPrev = enPrev = 0.0f;
            for (int k = 1; k <= recent; ++k) { hfPrev = std::max (hfPrev, hfHist[k]); enPrev = std::max (enPrev, enHist[k]); }
            gateLin = std::pow (10.0f, gateDb / 20.0f);
        }
        const bool energyOnset = fastE > 1.7f * enPrev + 1.0e-9f;
        const bool brightOnset = hfE > 2.0f * hfPrev + 1.0e-10f;
        const bool bandsOnset  = picks.process (in);
        justPicked = false;
        if ((energyOnset || brightOnset || bandsOnset) && env > gateLin && onsetAge > (int) (0.045 * fs))
        {
            pick = true; justPicked = true; onsetAge = 0; candCount = 0;
            oldTau = have ? toTau (held) : 0.0f; envAtPick = envHist[(envPos + 32 - 6) & 31];
            sinceOnsetDec = (int) (0.004 * fsd);                               // le coup a commence ~4 ms avant d'etre reconnu
        }
        if (onsetAge < (1 << 28)) ++onsetAge;

        float y = hp.process (in);
        for (auto& f : lp) y = f.process (y);
        if (++decCount < decim) return None;
        decCount = 0;
        ring[writePos] = y;
        ringQ[writePos] = qHp[1].process (qHp[0].process (y));
        writePos = (writePos + 1) & (ringSize - 1);
        if (sinceOnsetDec < (1 << 24)) ++sinceOnsetDec;
        if (++hopCount < hop) return None;
        hopCount = 0;
        if (have && std::fabs (held - qMidi) > 3.0f) setQuietFilter();
        const Event e = analyse (gateDb, lowListen);
        // note tenue par la voix dont la mesure generale est brouillee (harmonique qui domine, corde qui faiblit) :
        // ses mouvements restent suivis de proche en proche
        if (e == None && gateLow == 0 && lowListen && have && ! pick && candCount == 0 && noteAge > (int) (0.12 * fsd) / hop) return followQuiet (false);
        return e;
    }

    bool  hasPitch() const { return have; }
    bool  pickPending() const { return pick; }        // un coup de mediator attend encore sa hauteur
    bool  pickedNow() const { return justPicked; }    // coup de mediator reconnu sur cet echantillon
    float midi() const { return held; }               // hauteur suivie, en demi-tons MIDI (continue)
    float rawMidi() const { return lastRaw; }         // derniere mesure brute (pour le suivi des gestes)
    double logHz() const { return std::log (440.0) + (held - 69.0) * 0.05776226504666211; }
    float clarity = 0.0f;

private:
    static float toDb (float a) { return a > 1.0e-6f ? 20.0f * std::log10 (a) : -120.0f; }
    inline float at (int back) const { return ring[(writePos - 1 - back) & (ringSize - 1)]; }
    inline float rd (float p) const { const int i = (int) p; const float f = p - (float) i; const float a = at (i); return a + f * (at (i + 1) - a); }
    float toMidi (float tau) const { return 69.0f + 12.0f * std::log2 ((float) fsd / tau / 440.0f); }
    float toTau (float m) const { return (float) (fsd / (440.0 * std::pow (2.0, (m - 69.0) / 12.0))); }

    Event accept (float m, Event e)
    {
        held = lastRaw = m; have = true; pick = false; candCount = 0;
        if (e == NewPicked || e == NewLegato) { noteAge = 0; peakDb = envDb; }
        return e;
    }

    Event analyse (float gateDb, bool lowListen)
    {
        envDb = toDb (env);
        envHist[envPos] = envDb; envPos = (envPos + 1) & 31;
        peakDb = std::max (peakDb - 0.004f, envDb);
        if (noteAge < (1 << 20)) ++noteAge;
        if (envDb >= gateDb) gateLow = 0; else if (envDb < gateDb - 6.0f) ++gateLow;
        const bool quiet = gateLow * hop * decim > (int) (0.040 * fs);
        if (quiet) { pick = false; candCount = 0; }
        // bruit de fond de la guitare (souffle, ronflette) : appris quand rien ne joue ; en dessous, la note tenue ne bouge plus
        if (quiet && ! lowListen) floorDb += (envDb - floorDb) * (envDb < floorDb ? 0.2f : 0.02f);
        else floorDb = std::min (floorDb, envDb);
        if (quiet && (! have || ! lowListen || envDb < std::max (floorDb + 5.0f, gateDb - 45.0f))) return None;

        if (quiet) return followQuiet (true);

        float tau = 0.0f, clar = 0.0f;
        farOther = false;
        bool ok = detect (tau, clar);
        if (pick && have) ok = withoutOldNote (tau, clar, ok);
        clarity = clar;
        if (! ok || clar < 0.65f) return None;               // mesure ratee : la hauteur est gardee
        float m = toMidi (tau);
        farOther = have && std::fabs (m - held) > 4.0f && clar > 0.9f;

        if (! have)
        {
            // premiere note : 2 mesures d'accord (3 si la forme d'onde est encore brouillee)
            if (! confirm (m, clar >= 0.87f ? 2 : 3)) return None;
            return accept (m, NewPicked);
        }

        const float dev = m - held, step = m - lastRaw;

        // ---- la meme note, ou un mouvement continu (bend, vibrato, slide) ----
        if (std::fabs (dev) < 0.7f || (std::fabs (step) < 0.8f && std::fabs (dev) < 2.5f && clar > 0.85f))
        {
            const bool was = pick;
            if (was && std::fabs (dev) > 0.35f && ! confirm (m, 3)) return None;  // demi-ton voisin rejoue : a confirmer
            pick = false; candCount = 0; lastRaw = m;
            held += dev * (was ? 1.0f : std::clamp (0.45f + 3.0f * std::fabs (dev), 0.45f, 0.85f));   // stable au repos, vif pendant un bend
            if (was) noteAge = 0;
            return was ? SameNote : Moved;
        }
        // ---- autre hauteur : la note tenue sonne-t-elle encore ? ----
        const float heldTau = toTau (held);
        const int ht = (int) std::lround (heldTau);
        const bool octaveUp = std::fabs (dev - 12.0f) < 0.6f || std::fabs (dev - 24.0f) < 0.6f || std::fabs (dev - 19.02f) < 0.6f;
        const bool harmonic = octaveUp || std::fabs (dev + 12.0f) < 0.6f || std::fabs (dev + 24.0f) < 0.6f || std::fabs (dev + 19.02f) < 0.6f;
        if (ht + 2 > lastTop)
        {
            if (pick) return None;                                             // la periode de la note tenue n'est pas encore visible
        }
        else
        {
            float v = 0.0f;
            for (int d = -2; d <= 2; ++d) v = std::max (v, nsdf[ht + d]);
            // sous-harmonique (2 a 8 periodes de la note tenue) : la note tenue explique deja le signal
            const float mult = tau / heldTau, whole = std::round (mult);
            const bool sub = whole >= 2.0f && std::fabs (mult - whole) < 0.035f * whole;
            const float subMin = pick ? 0.75f : (whole < 2.5f ? 0.60f : 0.30f);
            if (sub && whole > 2.5f && envDb < peakDb - 26.0f) { pick = false; candCount = 0; return None; }
            if ((sub && v >= subMin) || (! pick && dev < -4.5f && v >= 0.94f * clar)) { candCount = 0; return None; }
            if (octaveUp && v >= 0.80f && oddResidue (tau, ht) >= 0.014f) { candCount = 0; if (sinceOnsetDec > (int) (0.10 * fsd)) pick = false; return None; }
        }

        if (pick)
        {
            float coh, ratio; continuity (tau, coh, ratio);
            if (ratio < 0.10f || (envDb < peakDb - 26.0f && envDb < envAtPick + 3.0f)) { pick = false; candCount = 0; return None; }       // corde etouffee, pas un coup
            int need = clar >= 0.87f ? 2 : 3;
            if (harmonic) need += 2;
            if (! confirm (m, need)) return None;
            return accept (m, NewPicked);
        }

        // ---- changement sans coup de mediator : hammer-on, pull-off, slide ----
        // rien ne change pendant qu'une note s'eteint (il ne reste que les autres cordes et les bruits de main)
        const float before = envHist[(envPos + 32 - 20) & 31];
        const bool early = noteAge < (int) (0.10 * fsd) / hop;                     // note tout juste choisie : correction plus rapide
        if (envDb < before - 6.0f || envDb < peakDb - 26.0f || clar < (early ? 0.80f : 0.88f)) { candCount = 0; return None; }
        int need = early ? 5 : 9;                                                   // ~18 ms / ~32 ms
        if (harmonic || std::fabs (std::fabs (dev) - 7.0f) < 0.5f) need *= 2;
        if (std::fabs (dev) > 12.6f) need *= 2;                                    // plus d'une octave sans coup : tres rare (tapping)
        if (dev > 6.0f && envDb < peakDb - 10.0f && hiddenOctave (tau)) m -= 12.0f;   // fin de note : la fondamentale est faible mais bien la
        else if (dev < -4.5f && nsdfNear (tau * 0.5f) >= 0.90f) m += 12.0f;       // grande descente sans coup : periode double prise pour la note
        if (std::fabs (m - held) < 0.7f) { candCount = 0; return None; }
        if (! confirm (m, need)) return None;
        return accept (m, early ? NewPicked : NewLegato);
    }

    // Corde presque muette, note encore chantee par la voix : la hauteur est cherchee seulement autour de la derniere mesure (+- 3 demi-tons),
    // sur un signal sans ronflette ni bruits graves. Bends, vibrato et tige sont suivis, jamais une autre note.
    Event followQuiet (bool catchUp)
    {
        const float c0 = toTau (lastRaw);
        const int lo = std::max (tauMin, (int) std::floor (c0 * 0.835f)), hi = std::min (tauMax, (int) std::ceil (c0 * 1.195f));
        // periode courte : mesure sur plusieurs periodes a la fois, la precision d'un echantillon ne suffirait pas
        const int k = std::clamp ((int) (0.008 * fsd / c0), 1, 4);
        const int w = std::max ((int) (0.014 * fsd), (int) (1.5f * c0));
        const int need = w + hi * k + k + 2;
        if (hi - lo < 2 || need >= ringSize) return None;
        for (int i = 0; i < need; ++i) lin[need - 1 - i] = ringQ[(writePos - 1 - i) & (ringSize - 1)];
        linEnd = need;
        auto corr = [&] (int t)
        {
            const float* p = lin + need - w; const float* q = p - t; float r = 0.0f, m = 1.0e-12f;
            for (int i = 0; i < w; ++i) { r += p[i] * q[i]; m += p[i] * p[i] + q[i] * q[i]; }
            return 2.0f * r / m;
        };
        // une periode seule, puis affinee sur k periodes autour de chaque candidat
        int b = -1; float bs = -1.0f, bv = 0.0f;
        for (int t = lo; t <= hi; ++t)
        {
            const float v = nsdf[t] = corr (t), s = v - 0.02f * std::fabs (toMidi ((float) t) - lastRaw);
            if (s > bs) { bs = s; bv = v; b = t; }
        }
        if (b <= lo || b >= hi || bv < (catchUp ? 0.72f : farOther && c0 >= 12.0f ? 0.75f : 0.85f)) { candCount = 0; return None; }   // ronflette stable qui couvre la note : seuil plus bas
        float tau = parabola (b, nsdf[b - 1], nsdf[b], nsdf[b + 1]);
        for (int j = 2; j <= k; ++j)
        {
            const int c = (int) std::lround (tau * (float) j);
            float v[5]; int bi = 2;
            for (int d = 0; d < 5; ++d) { v[d] = corr (c + d - 2); if (v[d] > v[bi]) bi = d; }
            if (bi == 0 || bi == 4 || v[bi] < 0.72f) break;
            tau = parabola (c + bi - 2, v[bi - 1], v[bi], v[bi + 1]) / (float) j;
        }
        clarity = bv;
        const float m = toMidi (tau), dev = m - held;
        if (std::fabs (m - lastRaw) > 0.9f && (! catchUp || ! confirm (m, 4))) return None;     // perdu de vue pendant un geste tres rapide : rattrape
        candCount = 0; lastRaw = m;
        held += dev * std::clamp (0.30f + 3.0f * std::fabs (dev), 0.30f, 0.85f);
        return Moved;
    }

    // la meme hauteur (a 0,35 demi-ton pres) doit revenir n fois de suite
    bool confirm (float m, int n)
    {
        if (candCount > 0 && std::fabs (m - candMidi) < 0.35f) ++candCount; else candCount = 1;
        candMidi = m;
        return candCount >= n;
    }

    bool detect (float& tauOut, float& clar)
    {
        const int need = std::min (ringSize - 1, (int) (tauMax * 0.8f) + tauMax + 8 + wMin);
        for (int i = 0; i < need; ++i) lin[need - 1 - i] = at (i);
        linEnd = need;

        // apres un coup de mediator, seule la partie qui suit le coup compte : l'ancienne note ne trompe plus la mesure
        avail = sinceOnsetDec < (int) (0.5 * fsd) ? sinceOnsetDec + 8 : (1 << 24);
        int top = tauMax;
        nsdf[0] = 1.0f;
        for (int t = 1; t <= tauMax + 1; ++t) nsdf[t] = 0.0f;
        for (int t = 1; t <= tauMax + 1; ++t)
        {
            if (std::max (wMin, (int) (t * 0.8f)) + t > avail) { top = std::min (tauMax, t - 2); break; }
            nsdf[t] = nsdfAt (t);
        }
        lastTop = top;
        if (top < tauMin + 2) return false;

        // un maximum par lobe positif, apres le premier passage sous zero
        int nKeys = 0, t = 1; float best = 0.0f;
        // lobe du decalage nul : une corde grave qui sonne encore peut l'empecher de repasser sous zero ;
        // une bosse franche a l'interieur (creux puis maximum) est alors une vraie periode
        {
            float lo = 1.0f;
            while (t <= top && nsdf[t] > 0.0f)
            {
                lo = std::min (lo, nsdf[t]);
                if (t >= tauMin && t + 1 <= top && nsdf[t] >= nsdf[t - 1] && nsdf[t] > nsdf[t + 1] && nsdf[t] > 0.5f && nsdf[t] > lo + 0.25f && nKeys < maxKeys)
                { keyIdx[nKeys++] = t; best = std::max (best, nsdf[t]); lo = nsdf[t]; }
                ++t;
            }
        }
        while (t <= top)
        {
            while (t <= top && nsdf[t] <= 0.0f) ++t;
            int bi = -1; float bv = 0.0f;
            while (t <= top && nsdf[t] > 0.0f) { if (nsdf[t] > bv) { bv = nsdf[t]; bi = t; } ++t; }
            if (bi >= tauMin && (t <= top || top == tauMax) && nKeys < maxKeys) { keyIdx[nKeys++] = bi; best = std::max (best, bv); }
        }
        if (nKeys == 0 || best < 0.3f) return false;
        int sel = keyIdx[0];
        for (int i = 0; i < nKeys; ++i) if (nsdf[keyIdx[i]] >= 0.96f * best) { sel = keyIdx[i]; break; }

        // fondamentale faible des cordes graves : periode double ou triple si elle est nettement meilleure
        if (nsdf[sel] < 0.90f)
            for (int mult = 2; mult <= 3; ++mult)
            {
                const int cand = sel * mult;
                if (cand + 3 > top) break;
                int ci = cand; float cv = nsdf[cand];
                for (int d = -3; d <= 3; ++d) if (nsdf[cand + d] > cv) { cv = nsdf[cand + d]; ci = cand + d; }
                if (cv > 0.85f && cv > nsdf[sel] + 0.10f) { sel = ci; break; }
            }
        clar = nsdf[sel];
        float tau = parabola (sel, nsdf[sel - 1], nsdf[sel], nsdf[sel + 1]);

        // power chord (fondamentale + quinte) : sa periode commune est le double de celle de la fondamentale.
        // Si la periode de la quinte explique a elle seule le signal, c'est une note seule (l'ancienne note resonne encore)
        const float half = tau * 0.5f;
        if (half >= (float) tauMin && chordResidue (half) < 0.05f) tau = nsdfNear (half * 2.0f / 3.0f) >= 0.80f ? half * 2.0f / 3.0f : half;
        else if (clar < 0.93f)
        {
            float bestR = 1.0f, bestT = 0.0f, t0 = (float) tauMax * 0.985f;
            for (int i = 0; i < 60 && t0 > (float) tauMin; ++i, t0 *= 0.971532f) { const float r = chordResidue (t0); if (r < bestR) { bestR = r; bestT = t0; } }
            if (bestR < 0.13f && bestR < 0.35f * (1.0f - clar) && nsdfNear (bestT * 2.0f / 3.0f) < 0.80f)
            { tau = bestT; clar = std::max (clar, 1.0f - bestR); refine (tau, 2); tauOut = lastTau = tau; return true; }
        }

        refine (tau, 1);
        tauOut = lastTau = tau;
        return tau > 1.0f;
    }

    // Juste apres un coup de mediator, l'ancienne note resonne souvent encore sous la nouvelle : le melange des deux a une
    // periode commune bien plus longue (fausse note grave). L'ancienne note, connue, est retiree par un peigne avant une 2e mesure.
    bool withoutOldNote (float& tau, float& clar, bool ok)
    {
        const int S = sinceOnsetDec;                                              // echantillons depuis le coup
        if (oldTau < 2.0f || S > (int) (0.25 * fsd)) return ok;
        const int n = std::min (S, 2 * tauMax);
        double ex = 0.0, ey = 0.0;
        for (int i = 0; i < n; ++i) { const float a = at (i); clean[i] = a - rd ((float) i + oldTau); ex += a * a; ey += clean[i] * clean[i]; }
        if (ey < 0.02 * ex) return ok;                                            // il ne reste rien : meme note, ou sa sous-harmonique

        // comparaison seulement entre instants ou le peigne contient la meme chose (avant ou apres le coup)
        const int lim = S - (int) std::ceil (oldTau) - 1;
        const int topB = std::min (tauMax, (int) ((float) S / 1.8f));
        if (topB < tauMin + 2) return ok;
        float best = 0.0f; int nKeys = 0;
        for (int t = 0; t <= topB; ++t)
        {
            const int w = std::max (wMin, (int) ((float) t * 0.8f));
            double r = 0.0, m = 0.0; int k = 0;
            for (int i = 0; i + t < n && k < w; ++i)
            {
                if ((i < lim) != (i + t < lim)) continue;
                const float a = clean[i], b = clean[i + t]; r += a * b; m += a * a + b * b; ++k;
            }
            nsdfB[t] = (k * 5 >= w * 4 && m > 1.0e-10) ? (float) (2.0 * r / m) : 0.0f;
        }
        int t = 1;
        while (t <= topB && nsdfB[t] > 0.0f) ++t;
        while (t <= topB)
        {
            while (t <= topB && nsdfB[t] <= 0.0f) ++t;
            int bi = -1; float bv = 0.0f;
            while (t <= topB && nsdfB[t] > 0.0f) { if (nsdfB[t] > bv) { bv = nsdfB[t]; bi = t; } ++t; }
            if (bi >= tauMin && t <= topB && nKeys < maxKeys) { keyIdx[nKeys++] = bi; best = std::max (best, bv); }
        }
        if (nKeys == 0 || best < 0.80f) return ok;
        int sel = keyIdx[0];
        for (int i = 0; i < nKeys; ++i) if (nsdfB[keyIdx[i]] >= 0.86f * best) { sel = keyIdx[i]; break; }
        float tb = parabola (sel, nsdfB[sel - 1], nsdfB[sel], nsdfB[sel + 1]);
        const float cb = nsdfB[sel];
        if (std::fabs (toMidi (tb) - toMidi (oldTau)) < 0.6f) return ok;
        bool useB = ! ok || clar < cb;
        if (ok && ! useB)
        {
            const float mult = tau / tb, whole = std::round (mult);
            const float mo = tau / oldTau, wo = std::round (mo);
            const bool mixPeriod = wo >= 1.0f && std::fabs (mo - wo) < 0.03f * wo;                     // multiple de l'ancienne note aussi
            useB = (mixPeriod && whole >= 2.0f && std::fabs (mult - whole) < 0.03f * whole && cb >= 0.80f)   // periode commune du melange
                || (std::fabs (toMidi (tau) - toMidi (oldTau)) < 0.75f && cb >= 0.85f);                // l'ancienne note masque un demi-ton voisin
        }
        if (! useB) return ok;
        for (int k = 2; k <= 4; k *= 2)                                             // justesse sur 2 puis 4 periodes
        {
            const int c = (int) std::lround (tb * (float) k);
            if (c + 1 > topB || nsdfB[c] < 0.75f || nsdfB[c - 1] <= 0.0f || nsdfB[c + 1] <= 0.0f) break;
            int bi = c; if (nsdfB[c - 1] > nsdfB[bi]) bi = c - 1; if (nsdfB[c + 1] > nsdfB[bi]) bi = c + 1;
            if (bi + 1 > topB) break;
            tb = parabola (bi, nsdfB[bi - 1], nsdfB[bi], nsdfB[bi + 1]) / (float) k;
        }
        tau = lastTau = tb; clar = cb;
        return true;
    }

    float nsdfNear (float tau) const
    {
        const int c = (int) std::lround (tau); float v = 0.0f;
        for (int d = -1; d <= 1; ++d) if (c + d > 0 && c + d <= lastTop) v = std::max (v, nsdf[c + d]);
        return v;
    }

    static float parabola (int i, float a, float b, float c)
    {
        const float den = a - 2.0f * b + c;
        return (float) i + (std::fabs (den) > 1.0e-9f ? std::clamp (0.5f * (a - c) / den, -0.5f, 0.5f) : 0.0f);
    }

    // justesse : la periode est mesuree sur 2, 4 puis 8 periodes (tant que le signal disponible le permet)
    void refine (float& tau, int first)
    {
        for (int k = first == 1 ? 2 : first; k <= 8; k *= 2)
        {
            const int c = (int) std::lround (tau * (float) k);
            if (c + 2 > (first == 1 ? 90 : tauMax) || c + 2 + std::max (wMin, (int) (c * 0.8f)) > avail) return;
            int bi = c; float v[5];
            for (int d = -2; d <= 2; ++d) { v[d + 2] = nsdfAt (c + d); if (v[d + 2] > v[bi - c + 2]) bi = c + d; }
            if (bi == c - 2 || bi == c + 2 || v[bi - c + 2] < 0.8f) return;
            tau = parabola (bi, v[bi - c + 1], v[bi - c + 2], v[bi - c + 3]) / (float) k;
        }
    }

    // energie qui reste apres deux peignes (fondamentale et quinte)
    float chordResidue (float T) const
    {
        const float q = T * 2.0f / 3.0f; const int w = std::max ((int) (0.010 * fsd), (int) (0.6f * T));
        if (w + (int) (T + q) + 3 > avail) return 2.0f;
        double e = 0, m = 0;
        for (int i = 0; i < w; ++i)
        {
            const float a = at (i), b = rd (i + T), c = rd (i + q), d = rd (i + T + q), y = a - b - c + d;
            e += y * y; m += a * a + b * b + c * c + d * d;
        }
        return m > 1e-12 ? (float) (e / m) : 1.0f;
    }

    // ce qui reste apres un peigne accorde sur la nouvelle note : les harmoniques impaires de l'ancienne, si elle sonne encore
    float oddResidue (float tau, int w) const
    {
        double ex = 0.0, ey = 0.0;
        for (int i = 0; i < w; ++i) { const float x = at (i), d = x - rd ((float) i + tau); ex += x * x; ey += d * d; }
        return ex > 1e-12 ? (float) (ey / (4.0 * ex)) : 0.0f;
    }

    // la vraie periode est-elle le double ? les harmoniques impaires, meme tres faibles, changent de signe a chaque periode trouvee
    bool hiddenOctave (float tau) const
    {
        if (2.0f * tau > (float) tauMax) return false;
        const int w = std::max (wMin, (int) (1.6f * tau));
        if (w + 2 * (int) tau + 4 > avail) return false;
        double ex = 0.0, ey = 0.0, r = 0.0;
        for (int i = 0; i < w; ++i)
        {
            const float x = at (i), b = rd ((float) i + tau), c = rd ((float) i + 2.0f * tau), y0 = x - b, y1 = b - c;
            ex += x * x; ey += y0 * y0 + y1 * y1; r += y0 * y1;
        }
        return ey > 0.004 * ex && 2.0 * r < -0.75 * ey;
    }

    // rapport d'energie apres / avant le coup (faible : la corde vient d'etre etouffee)
    void continuity (float T, float& coh, float& ratio) const
    {
        const int S = std::min (sinceOnsetDec, 2000), L = std::max (8, std::min ((int) T, S));
        double e1 = 0, e0 = 0;
        for (int i = 0; i < L; ++i) { const float a = at (i), b = at (S + 40 + i); e1 += a * a; e0 += b * b; }
        ratio = (float) ((e1 + 1e-12) / (e0 + 1e-12)); coh = 0.0f;
    }

    float nsdfAt (int tau) const
    {
        const int w = std::max (wMin, (int) ((float) tau * 0.8f)), i0 = linEnd - w;
        if (i0 - tau < 0) return 0.0f;
        const float* p = lin + i0; const float* q = p - tau;
        float r = 0.0f, m = 1.0e-12f;
        for (int i = 0; i < w; ++i) { r += p[i] * q[i]; m += p[i] * p[i] + q[i] * q[i]; }
        return m > 1.0e-10f ? 2.0f * r / m : 0.0f;
    }

    static constexpr int ringSize = 8192, hop = 32, recent = 18, maxLag = 1400, maxKeys = 64;
    double fs = 48000.0, fsd = 8000.0;
    int decim = 6, tauMin = 5, tauMax = 240, wMin = 96, hfLen = 120;
    float relCoef = 0, fastCoef = 0, hfCoef = 0, gateLin = 1.0e-3f;
    PickDetector picks;
    TrackBiquad hp, hfHp, lp[3], qHp[2];
    float qMidi = 1000.0f, ringQ[ringSize] {};
    float ring[ringSize] {}, lin[ringSize] {}, nsdf[maxLag + 4] {}, nsdfB[maxLag + 4] {}, clean[2 * maxLag + 4] {};
    float oldTau = 0.0f, envAtPick = -120.0f;
    float hfHist[recent + 2] {}, enHist[recent + 2] {}, envHist[32] {};
    float hfE = 0, hfBlock = 0, hfPrev = 0, enPrev = 0, enBlock = 0, fastE = 0, env = 0, envDb = -120.0f, peakDb = -120.0f, floorDb = -120.0f;
    int hfCount = 0, decCount = 0, hopCount = 0, writePos = 0, envPos = 0, linEnd = 0, avail = 0, lastTop = 0;
    int sinceOnsetDec = 1 << 24, onsetAge = 1 << 20, noteAge = 1 << 20, gateLow = 0;
    int keyIdx[maxKeys] {};
    bool have = false, pick = false, justPicked = false, farOther = false;
    float held = 0.0f, lastRaw = 0.0f, candMidi = -1.0f, lastTau = 0.0f;
    int candCount = 0;
};
} // namespace fantomine
