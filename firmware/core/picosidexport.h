/*
 * picosid-grue: residfp's filter model (with a chip profile applied) into the fixed-point
 * filter's parameter block (core/pfilter6581.h), and the helpers the host tools use. A
 * friend of the residfp classes (see the friend lines marked picosid in our residfp copy).
 *
 * The same code reads a normal residfp build (the PC tools: every 64th entry of the 64K
 * tables) and a RESIDFP_SAMPLED one (the board: only those entries are built).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_PICOSIDEXPORT_H
#define PICOSID_PICOSIDEXPORT_H

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>

#include "SID.h"
#include "Filter6581.h"
#include "FilterModelConfig6581.h"
#include "Integrator6581.h"
#ifndef PICOSID_NO_8580
#include "Filter8580.h"
#include "FilterModelConfig8580.h"
#include "Integrator8580.h"
#endif
#include "Voice.h"
#include "Sampled.h"

extern "C" {
#include "pfilter6581.h"
#ifndef PICOSID_NO_8580
#include "pfilter8580.h"
#endif
}

namespace reSIDfp
{

/// friend of the residfp classes (see the friend lines marked picosid)
struct PicosidExport
{
    /// the op-amp tables, once, after a profile applied with deferTables set
    static void buildTables(SID& sid)
    {
        sid.config6581->buildTables();
    }

    static bool build(SID& sid, pf6581_params& p, int div)
    {
        if (sid.model != MOS6581)
            return false;
        FilterModelConfig6581& c = *sid.config6581;
        Filter6581& flt = *sid.filter6581;
        const Integrator6581& hp = flt.hpIntegrator;
        const Integrator6581& bp = flt.bpIntegrator;

        sampleTables(c, p);
        for (int k = 0; k < PF_N; k++)
            p.vcrIds[k] = c.getVcr_n_Ids_term(slot(k, 1 << 16));
        for (int i = 0; i < 2048; i++)
            p.fcDac[i] = flt.f0_dac[i];

        // the integrators, with the chip's Vth offset (solveVth's Vddt and Vt)
        p.nVddt = hp.nVddtShifted;
        p.nVt = hp.nVtShifted;
        p.nVmin = hp.nVmin;
        p.snakeK = c.getNormalizedCurrentFactor<19>(hp.wlSnake);
        p.rateDiv = div < 1 ? 1 : div;
        p.capHp = hp.capScale * p.rateDiv;
        p.capBp = bp.capScale * p.rateDiv;
        // the gate table: Vg = Vddt - sqrt(i << 16), as residfp's vcr_nVg but for this Vddt
        const int64_t vs = p.nVddt;
        p.vgMaxIndex = static_cast<int32_t>((vs * vs) >> 16);
        if (p.vgMaxIndex > (PF_VG_N - 2) << PF_SHIFT)
        {
            std::fprintf(stderr, "fixed filter: Vth offset out of the gate table's range\n");
            return false;
        }
        for (int k = 0; k < PF_VG_N; k++)
            p.vcrVg[k] = static_cast<int32_t>(static_cast<double>(vs)
                - std::sqrt(static_cast<double>(k << PF_SHIFT) * 65536.));
        for (int i = 0; i < PF_VG_HEAD; i++)
            p.vcrVgHead[i] = static_cast<int32_t>(static_cast<double>(vs)
                - std::sqrt(static_cast<double>(i) * 65536.));

        // the voices: N16 * (v * range + dc[env] - vmin)
        const double n16 = c.N16;
        p.voiceK = static_cast<int32_t>(std::lround(n16 * c.voice_voltage_range * 4096.));
        p.mixK = static_cast<int32_t>(std::lround(n16 * c.voice_voltage_range
                                                  * c.mixerVoiceScale * 4096.));
        for (int e = 0; e < 256; e++)
        {
            p.voiceDC[e] = std::llround(n16 * (c.voiceDCTable[e] - c.vmin) * 134217728.);
            p.mixDC[e] = std::llround(n16 * (c.mixerVoiceDCTable[e] - c.vmin) * 134217728.);
        }
        p.extFilt = c.getNormalizedVoice(0.f, 0);
        p.extMix = c.getNormalizedMixerVoiceDC(0.f, 0);

        p.spreadVddt = static_cast<int32_t>(std::lround(c.getNormalizedVddt()));
        p.summerSpread = ablation.noSummerSpread ? 0
            : static_cast<int32_t>(std::lround(flt.summerSpread * 4096.));
        p.mixerSpread = ablation.noMixerSpread ? 0
            : static_cast<int32_t>(std::lround(flt.mixerSpread * 4096.));
        p.routeDC = flt.routeDC;
        return true;
    }

    /// every 64th entry of a 64K-entry table, and its last one (a RESIDFP_SAMPLED build
    /// keeps only those: sampledSlot finds them in either)
    static int slot(int k, int len)
    {
        static_assert(SAMPLED_SHIFT == 0 || SAMPLED_SHIFT == PF_SHIFT, "the same entries");
        const int m = len >> PF_SHIFT;
        return sampledSlot(k < m ? k << PF_SHIFT : len - 1, len);
    }

    /// the op-amp, summer, mixer, resonance and volume tables (either chip's block)
    template<class P>
    static void sampleTables(const FilterModelConfig& c, P& p)
    {
        auto sample = [&](uint16_t* dst, const uint16_t* src, int len) {
            for (int k = 0; k <= (len >> PF_SHIFT); k++)
                dst[k] = src[slot(k, len)];
        };
        for (int k = 0; k < PF_N; k++)
            p.opampRev[k] = c.getOpampRev(slot(k, 1 << 16));
#if PF_AVGIDX
        static_assert(SAMPLED_SHIFT == 0, "a host experiment: needs the full tables");
        auto sampleAvg = [&](uint16_t* dst, const uint16_t* src, int n) {
            for (int k = 0; k < PF_N; k++)
            {
                const int i = k * (n << PF_SHIFT);
                dst[k] = src[i < (n << 16) ? i : (n << 16) - 1];
            }
        };
        {
            int src = 0;
            for (int n = 2; n <= 6; n++)
            {
                sampleAvg(p.summer + (n - 2) * PF_N, c.summer + src, n);
                src += sampledLen(n << 16);
            }
            p.mixer[0] = p.mixer[1] = c.mixer[0];
            src = 1;
            for (int n = 1; n <= 7; n++)
            {
                sampleAvg(p.mixer + 2 + (n - 1) * PF_N, c.mixer + src, n);
                src += sampledLen(n << 16);
            }
        }
#else
        {
            int src = 0, dst = 0;
            for (int n = 2; n <= 6; n++)
            {
                sample(p.summer + dst, c.summer + src, n << 16);
                src += sampledLen(n << 16);
                dst += (n << (16 - PF_SHIFT)) + 1;
            }
            p.mixer[0] = p.mixer[1] = c.mixer[0];
            src = 1;
            dst = 2;
            for (int n = 1; n <= 7; n++)
            {
                sample(p.mixer + dst, c.mixer + src, n << 16);
                src += sampledLen(n << 16);
                dst += (n << (16 - PF_SHIFT)) + 1;
            }
        }
#endif
        for (int r = 0; r < 16; r++)
        {
            sample(p.resonance[r], c.resonance + r * sampledLen(1 << 16), 1 << 16);
            sample(p.volume[r], c.volume + r * sampledLen(1 << 16), 1 << 16);
        }
    }

#ifndef PICOSID_NO_8580
    /// the 8580's block: the tables, the cutoff DAC, the curve, the profile's terms
    static bool build8580(SID& sid, pf8580_params& p, int div)
    {
        if (sid.model != CSG8580 || sid.filter8580 == nullptr)
            return false;
        return build8580(*sid.filter8580, sid.envDAC[255], p, div);
    }

    /**
     * A profile's 8580 block without a SID (the board's build, RESIDFP_SAMPLED): a config
     * of its own with the chip's resonance, its tables built straight into p, a filter on
     * it with the profile's curve, switch DC and sample level. Every build alike (no shared
     * instance whose tables another profile overwrote). The voice DACs: SID::voiceDACs8580.
     */
    static bool buildProfile8580(double curve, double resonance, int switchDC, int sampleLevel,
                                 pf8580_params& p, float osc[4096], float env[256], int div)
    {
#ifdef RESIDFP_SAMPLED
        FilterModelConfig::nextTables = { p.summer, p.mixer + 1, p.volume[0], p.resonance[0] };
#endif
        std::unique_ptr<FilterModelConfig8580> c(new FilterModelConfig8580(resonance));
#ifdef RESIDFP_SAMPLED
        FilterModelConfig::nextTables = FilterModelConfig::Storage();
#endif
        std::unique_ptr<Filter8580> flt(new Filter8580(*c));
        flt->setFilterCurve(curve);
        flt->setSwitchDC(switchDC);
        flt->setVolumeDC(sampleLevel);
        flt->setChipLeak();
        SID::voiceDACs8580(osc, env);
        return build8580(*flt, env[255], p, div);
    }

    static bool build8580(Filter8580& flt, float envFull, pf8580_params& p, int div)
    {
        const FilterModelConfig& c = flt.m_fmc;
        const Integrator8580& hp = flt.hpIntegrator;
        const Integrator8580& bp = flt.bpIntegrator;
        if (flt.leakPast != 0. || flt.leakRouted != 0.f || flt.leakTri != 1.f
            || flt.leakPulse != 1.f || flt.leakNoise != 1.f || (flt.leakOn && !flt.leakRoutedOnly)
            || flt.summerSpread > 0. || flt.mixerSpread > 0. || flt.opampLoad > 0.f)
        {
            std::fprintf(stderr, "fixed 8580 filter: a term it doesn't have is on\n");
            return false;
        }

        sampleTables(c, p);
        for (int i = 0; i < 2048; i++)
            p.nDac[i] = c.getNormalizedCurrentFactor<17>(Filter8580::dacWL(i));
        p.nVgt = hp.nVgt;
        p.rateDiv = div < 1 ? 1 : div;
        p.capHp = hp.capScale * p.rateDiv;
        p.capBp = bp.capScale * p.rateDiv;

        const double n16 = c.N16;
        p.voiceK = static_cast<int32_t>(std::lround(n16 * c.voice_voltage_range * 4096.));
        p.pad0 = p.pad1 = 0;
        p.voiceDC = std::llround(n16 * (c.voiceDCTable[0] - c.vmin) * 134217728.);
        p.extFilt = c.getNormalizedVoice(0.f, 0);
        p.extMix = c.getNormalizedMixerVoiceDC(0.f, 0);

        p.routeDC = flt.routeDC;
        p.volumeDC = flt.volumeDC;
        p.unroutedExcess = static_cast<int32_t>(std::lround(flt.unroutedExcess * 1048576.));
        p.routedThru = static_cast<int32_t>(std::lround(flt.routedThru * 1048576.));
        p.leakThru = flt.leakOn ? static_cast<int32_t>(std::lround(flt.leakThru * 1048576.)) : 0;
        p.leakAlpha = static_cast<int32_t>(std::lround(
            (1. - std::pow(1. - 3.2e-5, p.rateDiv)) * 2147483648.));
        for (int i = 0; i < 4; i++)
            p.leakCount[i] = static_cast<int32_t>(std::lround(flt.leakCount[i] * 4096.));
        p.envFull = envFull;
        return true;
    }

    static void sync8580(SID& sid, pf8580& f)
    {
        Filter8580& flt = *sid.filter8580;
        f.Vhp = flt.Vhp;
        f.Vbp = flt.Vbp;
        f.Vlp = flt.Vlp;
        f.hp.vx = flt.hpIntegrator.vx;
        f.hp.vc = flt.hpIntegrator.vc;
        f.bp.vx = flt.bpIntegrator.vx;
        f.bp.vc = flt.bpIntegrator.vc;
        for (int i = 0; i < 3; i++)
            f.leakLp[i] = static_cast<int32_t>(std::lround(flt.leakLp[i] * 134217728.));
    }

    static void state8580(SID& sid, int32_t s[3])
    {
        Filter8580& flt = *sid.filter8580;
        s[0] = flt.Vhp;
        s[1] = flt.Vbp;
        s[2] = flt.Vlp;
    }
#endif

    /// a voice's waveform DAC output after output() ran this cycle, Q15 (no envelope)
    static int32_t lastWave(Voice& v)
    {
        const float x = v.lastWav * 32768.f;
        return static_cast<int32_t>(x + (x >= 0.f ? 0.5f : -0.5f));
    }

    /// the voice DAC tables of the SID (with its profile applied)
    static void voiceDACs(SID& sid, float* osc, float* env)
    {
        for (int i = 0; i < 4096; i++) osc[i] = sid.oscDAC[i];
        for (int i = 0; i < 256; i++) env[i] = sid.envDAC[i];
    }

    /// the residfp filter's state into the fixed one
    static void sync(SID& sid, pf6581& f)
    {
        Filter6581& flt = *sid.filter6581;
        f.Vhp = flt.Vhp;
        f.Vbp = flt.Vbp;
        f.Vlp = flt.Vlp;
        f.hp.vx = flt.hpIntegrator.vx;
        f.hp.vc = flt.hpIntegrator.vc;
        f.bp.vx = flt.bpIntegrator.vx;
        f.bp.vc = flt.bpIntegrator.vc;
    }

    static void state(SID& sid, int32_t s[3])
    {
        Filter6581& flt = *sid.filter6581;
        s[0] = flt.Vhp;
        s[1] = flt.Vbp;
        s[2] = flt.Vlp;
    }

    static uint16_t floatClock(SID& sid)
    {
        return sid.filter->clock(sid.voice[0], sid.voice[1], sid.voice[2]);
    }

    /// a voice's output after output() ran this cycle, Q15 (on the board the voices
    /// will give integers themselves)
    static int32_t lastOutput(Voice& v, uint8_t env)
    {
        const float x = v.lastWav * v.envDAC[env] * 32768.f;
        return static_cast<int32_t>(x + (x >= 0.f ? 0.5f : -0.5f));
    }
};

} // namespace reSIDfp

#endif
