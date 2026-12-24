// signaux de guitare synthetiques pour tester le suivi (corde pincee Karplus-Strong a hauteur variable)
#pragma once
#include <vector>
#include <cmath>
#include <random>
struct Seg { double t0, t1; double m0, m1; bool pick; };  // hauteur MIDI lineaire de m0 a m1 entre t0 et t1
struct Truth { std::vector<double> midi; std::vector<char> sounding; };
// corde pincee : bruit filtre injecte a chaque coup, ligne a retard fractionnaire suivant la hauteur
inline std::vector<float> renderString (const std::vector<Seg>& segs, double dur, double sr, Truth& tr,
                                         double decay = 0.9985, double pickLevel = 0.5, unsigned seed = 1, double brightness = 0.5)
{
    const int N = (int) (dur * sr);
    std::vector<float> out (N, 0.0f); tr.midi.assign (N, 0.0); tr.sounding.assign (N, 0);
    std::vector<double> line (8192, 0.0); int w = 0; std::mt19937 rng (seed); std::normal_distribution<double> nd (0, 1);
    double lp = 0.0; int injectLeft = 0; double curM = 0; bool on = false;
    size_t si = 0;
    for (int n = 0; n < N; ++n)
    {
        const double t = n / sr;
        while (si < segs.size() && t >= segs[si].t1) ++si;
        bool inSeg = si < segs.size() && t >= segs[si].t0;
        if (inSeg)
        {
            const auto& s = segs[si];
            curM = s.m0 + (s.m1 - s.m0) * (t - s.t0) / std::max (1e-9, s.t1 - s.t0);
            if (s.pick && n == (int) std::ceil (s.t0 * sr)) injectLeft = (int) (sr / (440.0 * std::pow (2.0, (curM - 69) / 12.0)));
            on = true;
        }
        else if (si < segs.size()) on = false;   // trou entre segments : corde etouffee
        const double f = 440.0 * std::pow (2.0, (curM - 69) / 12.0);
        const double D = sr / f - 0.5;
        // lecture fractionnaire
        double rp = w - D; while (rp < 0) rp += line.size();
        const int i0 = (int) rp; const double fr = rp - i0;
        const double a = line[i0 % line.size()], b = line[(i0 + 1) % line.size()];
        double y = a + (b - a) * fr;
        lp = lp + brightness * (y - lp);
        double fb = lp * (on || si >= segs.size() ? decay : 0.90);
        if (injectLeft > 0) { fb += pickLevel * nd (rng); --injectLeft; }
        line[w] = fb; w = (w + 1) % line.size();
        out[n] = (float) (y * 0.3);
        tr.midi[n] = curM; tr.sounding[n] = on;
    }
    return out;
}
