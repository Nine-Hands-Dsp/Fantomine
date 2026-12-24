#include <cstdio>
#include <string>
#include <cstdlib>
#include "gen.h"
// Fantomine : essai du suivi de hauteur sur des cordes de synthese (notes, riffs graves, tires, vibrato, tige, tremolo au mediator)
// g++ -O2 -std=c++17 tests/suivi_test.cpp -o suivi && REAL=1 ./suivi   (REAL : ronflette, souffle et clic du mediator ; SR : frequence)
#include "../FantomineDSP.h"
using namespace fantomine;
struct Sc { std::string name; std::vector<Seg> segs; double dur; double decay; double lvl; };

static void run (const Sc& sc, double sr, int& totGl, double& totOk)
{
    Truth tr; auto x = renderString (sc.segs, sc.dur, sr, tr, sc.decay, sc.lvl, (unsigned) sc.name.size());
    if (getenv ("REAL"))
    {   // guitare reelle : ronflette 50 Hz + harmoniques, souffle, clic du mediator
        std::mt19937 g (7); std::normal_distribution<double> nd (0, 1);
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double t = i / sr;
            x[i] += (float) (0.0018 * std::sin (6.2831853 * 50 * t) + 0.0012 * std::sin (6.2831853 * 150 * t + 1) + 0.0004 * nd (g));
        }
        for (auto& sg : sc.segs) if (sg.pick)
        {
            const int i0 = (int) (sg.t0 * sr); double hp = 0, prev = 0;
            for (int i = 0; i < (int) (0.004 * sr) && i0 + i < (int) x.size(); ++i) { const double w = nd (g); hp = w - prev; prev = w; x[i0 + i] += (float) (0.08 * hp * std::exp (-i / (0.001 * sr))); }
        }
    }
    TheremEngine e; e.prepare (sr); Params p; p.glide = 0.0f; p.vibrato = 0.0f; p.blend = 1.0f;
    const int B = 32; std::vector<float> out (B);
    // instants des coups
    std::vector<double> picks; double prevM = -100; for (auto& s : sc.segs) { if (s.pick && std::abs (s.m0 - prevM) > 0.5) picks.push_back (s.t0); prevM = s.m1; }   // seuls les coups qui changent de note
    double se = 0; int ns = 0;
    int good = 0, total = 0, glitches = 0, badRun = 0, silentBad = 0; double maxErr = 0;
    for (int n = 0; n + B <= (int) x.size(); n += B)
    {
        e.process (x.data() + n, out.data(), B, p);
        const int k = n + B - 1; const double t = k / sr;
        double sincePick = 1e9; for (double pt : picks) if (pt <= t) sincePick = t - pt;
        if (! tr.sounding[k]) continue;
        if (sincePick < 0.07) continue;                  // latence d'attaque toleree
        // fin de note : on regarde tant que la note est audible (rms locale)
        double r = 0; for (int i = n; i < n + B; ++i) r += x[i] * x[i]; r = std::sqrt (r / B);
        if (r < 0.003) continue;
        ++total;
        const double err = e.noteDetected ? std::abs (e.displayMidi - tr.midi[k]) : 99.0;
        if (getenv ("DBG") && sc.name == getenv ("DBG") && err >= 0.3 && (int) (t * 1000) % 10 < 1) printf ("    t=%.3f vrai=%.2f voix=%.2f amp=%.3f\n", t, tr.midi[k], e.displayMidi, e.displayAmp);
        double errL = 99.0;   // a une latence de 0 a 20 ms pres
        if (e.noteDetected) for (int l = 0; l <= 20; l += 2) errL = std::min (errL, std::abs (e.displayMidi - tr.midi[std::max (0, k - (int) (l * 0.001 * sr))]));
        se += err * err; ++ns;
        if (err < 0.3) ++good;
        if (errL < 0.6) badRun = 0; else if (++badRun == 3) ++glitches;
        if (err < 90) maxErr = std::max (maxErr, err); else ++silentBad;
    }
    printf ("  %-28s rms %4.0f c  ok %5.1f %%  sauts %3d  voix absente %4d/%d\n", sc.name.c_str(), ns ? 100.0 * std::sqrt (se / ns) : 0.0, 100.0 * good / std::max (1, total), glitches, silentBad, total);
    totGl += glitches; totOk += 100.0 * good / std::max (1, total);
}

int main()
{
    const double sr = getenv ("SR") ? atof (getenv ("SR")) : 48000.0;
    std::vector<Sc> scs;
    {   // notes detachees sur toute la tessiture (7 cordes en Sol jusqu'a l'aigu)
        Sc s { "notes detachees", {}, 0, 0.9990, 0.5 }; double t = 0.05;
        for (int m : { 31, 36, 40, 43, 45, 50, 52, 55, 57, 62, 64, 69, 72, 76, 81 }) { s.segs.push_back ({ t, t + 0.45, (double) m, (double) m, true }); t += 0.5; }
        s.dur = t + 0.3; scs.push_back (s);
    }
    {   // legato rapide : doubles croches a 140 bpm, coups alternes
        Sc s { "rythmique rapide 140", {}, 0, 0.9990, 0.5 }; double t = 0.05; const int mel[] = { 40, 43, 45, 47, 45, 43, 40, 38, 40, 47, 52, 50, 47, 45, 43, 40 };
        for (int r = 0; r < 2; ++r) for (int m : mel) { s.segs.push_back ({ t, t + 0.107, (double) m, (double) m, true }); t += 0.107; }
        s.dur = t + 0.4; scs.push_back (s);
    }
    {   // graves rapides (riff sur la 7e corde en Sol)
        Sc s { "riff grave 7 cordes", {}, 0, 0.9993, 0.5 }; double t = 0.05; const int mel[] = { 31, 31, 34, 31, 36, 31, 37, 36 };
        for (int r = 0; r < 2; ++r) for (int m : mel) { s.segs.push_back ({ t, t + 0.15, (double) m, (double) m, true }); t += 0.15; }
        s.dur = t + 0.4; scs.push_back (s);
    }
    {   // tire d'un ton et retour, pendant la tenue
        Sc s { "tire (bend) 1 ton", {}, 3.0, 0.9995, 0.5 };
        s.segs = { { 0.05, 0.50, 57, 57, true }, { 0.50, 0.70, 57, 59, false }, { 0.70, 1.00, 59, 59, false }, { 1.00, 1.20, 59, 57, false }, { 1.20, 1.50, 57, 57, false },
                   { 1.50, 1.65, 64, 64, true }, { 1.65, 1.80, 64, 66, false }, { 1.80, 2.60, 66, 66, false } };
        scs.push_back (s);
    }
    {   // tire rapide d'un demi-ton et d'un ton et demi (aigu)
        Sc s { "tires rapides", {}, 2.4, 0.9995, 0.5 };
        s.segs = { { 0.05, 0.3, 69, 69, true }, { 0.3, 0.36, 69, 70, false }, { 0.36, 0.6, 70, 70, false }, { 0.6, 0.66, 70, 69, false }, { 0.66, 0.9, 69, 69, false },
                   { 0.9, 1.0, 72, 72, true }, { 1.0, 1.08, 72, 75, false }, { 1.08, 1.6, 75, 75, false }, { 1.6, 1.7, 75, 72, false }, { 1.7, 2.1, 72, 72, false } };
        scs.push_back (s);
    }
    auto vib = [] (Sc& s, double t0, double t1, double m, double depth, double rate)
    {
        const double st = 0.004; double t = t0;
        while (t < t1) { const double a = m + depth * std::sin (6.2831853 * rate * (t - t0)), b = m + depth * std::sin (6.2831853 * rate * (t + st - t0)); s.segs.push_back ({ t, t + st, a, b, false }); t += st; }
    };
    {   // vibrato a la tige (tremolo) pendant la tenue qui s'eteint
        Sc s { "tige de vibrato (sustain)", {}, 3.6, 0.9996, 0.5 };
        s.segs.push_back ({ 0.05, 0.5, 52, 52, true }); vib (s, 0.5, 3.4, 52, 0.6, 5.5); scs.push_back (s);
    }
    {   // vibrato des doigts, note aigue
        Sc s { "vibrato doigts aigu", {}, 2.6, 0.9996, 0.5 };
        s.segs.push_back ({ 0.05, 0.4, 71, 71, true }); vib (s, 0.4, 2.4, 71.3, 0.3, 6.5); scs.push_back (s);
    }
    {   // tremolo au mediator sur une note tenue (coups toutes les 55 ms)
        Sc s { "tremolo mediator 55 ms", {}, 0, 0.9993, 0.35 }; double t = 0.05;
        for (int i = 0; i < 36; ++i) { s.segs.push_back ({ t, t + 0.055, 45, 45, true }); t += 0.055; }
        s.dur = t + 0.5; scs.push_back (s);
    }
    {   // tremolo au mediator + tire pendant le tremolo
        Sc s { "tremolo + tire", {}, 0, 0.9993, 0.35 }; double t = 0.05;
        for (int i = 0; i < 40; ++i) { const double m0 = i < 12 ? 64 : i < 18 ? 64 + (i - 12) / 3.0 : 66; s.segs.push_back ({ t, t + 0.06, m0, i >= 12 && i < 18 ? m0 + 1 / 3.0 : m0, true }); t += 0.06; }
        s.dur = t + 0.5; scs.push_back (s);
    }
    {   // tremolo au mediator dans le grave
        Sc s { "tremolo grave (Mi2)", {}, 0, 0.9993, 0.35 }; double t = 0.05;
        for (int i = 0; i < 30; ++i) { s.segs.push_back ({ t, t + 0.07, 40, 40, true }); t += 0.07; }
        s.dur = t + 0.5; scs.push_back (s);
    }
    {   // tige de vibrato large : +-1,25 demi-ton a 7 Hz
        Sc s { "tige large 250 cents", {}, 3.0, 0.9996, 0.5 };
        s.segs.push_back ({ 0.05, 0.4, 47, 47, true }); vib (s, 0.4, 2.8, 47, 1.25, 7.0); scs.push_back (s);
    }
    {   // plongeon a la tige : une octave vers le bas puis retour
        Sc s { "plongeon tige", {}, 3.0, 0.9997, 0.5 };
        s.segs = { { 0.05, 0.5, 52, 52, true }, { 0.5, 1.1, 52, 40, false }, { 1.1, 1.4, 40, 40, false }, { 1.4, 1.8, 40, 52, false }, { 1.8, 2.6, 52, 52, false } };
        scs.push_back (s);
    }
    {   // tire puis vibrato au sommet
        Sc s { "tire + vibrato sommet", {}, 2.8, 0.9996, 0.5 };
        s.segs = { { 0.05, 0.4, 62, 62, true }, { 0.4, 0.55, 62, 64, false } }; vib (s, 0.55, 2.4, 64, 0.35, 5.5); scs.push_back (s);
    }
    int gl = 0; double ok = 0;
    for (auto& s : scs) run (s, sr, gl, ok);
    printf ("TOTAL : moyenne ok %.1f %%, sauts %d\n", ok / scs.size(), gl);
}
