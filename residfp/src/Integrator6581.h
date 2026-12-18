/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2023 Leandro Nini <drfiemost@users.sourceforge.net>
 * Copyright 2007-2010 Antti Lankila
 * Copyright 2004, 2010 Dag Lem <resid@nimrod.no>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#ifndef INTEGRATOR6581_H
#define INTEGRATOR6581_H

#include "Integrator.h"
#include "FilterModelConfig6581.h"
#include "Sampled.h"

#include <cstdint>
#include <cstdlib>
#include <cassert>

// uncomment to enable use of the slope factor
// in the EKV model
// actually produces worse results, needs investigation
//#define SLOPE_FACTOR

#include "siddefs-fp.h"

namespace reSIDfp
{

/**
 * Find output voltage in inverting integrator SID op-amp circuits, using a
 * single fixpoint iteration step.
 *
 * A circuit diagram of a MOS 6581 integrator is shown below.
 *
 *                   +---C---+
 *                   |       |
 *     vi --o--Rw--o-o--[A>--o-- vo
 *          |      | vx
 *          +--Rs--+
 *
 * From Kirchoff's current law it follows that
 *
 *     IRw + IRs + ICr = 0
 *
 * Using the formula for current through a capacitor, i = C*dv/dt, we get
 *
 *     IRw + IRs + C*(vc - vc0)/dt = 0
 *     dt/C*(IRw + IRs) + vc - vc0 = 0
 *     vc = vc0 - n*(IRw(vi,vx) + IRs(vi,vx))
 *
 * which may be rewritten as the following iterative fixpoint function:
 *
 *     vc = vc0 - n*(IRw(vi,g(vc)) + IRs(vi,g(vc)))
 *
 * To accurately calculate the currents through Rs and Rw, we need to use
 * transistor models. Rs has a gate voltage of Vdd = 12V, and can be
 * assumed to always be in triode mode. For Rw, the situation is rather
 * more complex, as it turns out that this transistor will operate in
 * both subthreshold, triode, and saturation modes.
 *
 * The Shichman-Hodges transistor model routinely used in textbooks may
 * be written as follows:
 *
 *     Ids = 0                          , Vgst < 0               (subthreshold mode)
 *     Ids = K*W/L*(2*Vgst - Vds)*Vds   , Vgst >= 0, Vds < Vgst  (triode mode)
 *     Ids = K*W/L*Vgst^2               , Vgst >= 0, Vds >= Vgst (saturation mode)
 *
 * where
 *     K   = u*Cox/2 (transconductance coefficient)
 *     W/L = ratio between substrate width and length
 *     Vgst = Vg - Vs - Vt (overdrive voltage)
 *
 * This transistor model is also called the quadratic model.
 *
 * Note that the equation for the triode mode can be reformulated as
 * independent terms depending on Vgs and Vgd, respectively, by the
 * following substitution:
 *
 *     Vds = Vgst - (Vgst - Vds) = Vgst - Vgdt
 *
 *     Ids = K*W/L*(2*Vgst - Vds)*Vds
 *         = K*W/L*(2*Vgst - (Vgst - Vgdt)*(Vgst - Vgdt)
 *         = K*W/L*(Vgst + Vgdt)*(Vgst - Vgdt)
 *         = K*W/L*(Vgst^2 - Vgdt^2)
 *
 * This turns out to be a general equation which covers both the triode
 * and saturation modes (where the second term is 0 in saturation mode).
 * The equation is also symmetrical, i.e. it can calculate negative
 * currents without any change of parameters (since the terms for drain
 * and source are identical except for the sign).
 *
 * FIXME: Subthreshold as function of Vgs, Vgd.
 *
 *     Ids = I0*W/L*e^(Vgst/(Ut/k))   , Vgst < 0               (subthreshold mode)
 *
 * where
 *     I0 = (2 * uCox * Ut^2) / k
 *
 * The remaining problem with the textbook model is that the transition
 * from subthreshold to triode/saturation is not continuous.
 *
 * Realizing that the subthreshold and triode/saturation modes may both
 * be defined by independent (and equal) terms of Vgs and Vds,
 * respectively, the corresponding terms can be blended into (equal)
 * continuous functions suitable for table lookup.
 *
 * The EKV model (Enz, Krummenacher and Vittoz) essentially performs this
 * blending using an elegant mathematical formulation:
 *
 *     Ids = Is * (if - ir)
 *     Is = ((2 * u*Cox * Ut^2)/k) * W/L
 *     if = ln^2(1 + e^((k*(Vg - Vt) - Vs)/(2*Ut))
 *     ir = ln^2(1 + e^((k*(Vg - Vt) - Vd)/(2*Ut))
 *
 * For our purposes, the EKV model preserves two important properties
 * discussed above:
 *
 * - It consists of two independent terms, which can be represented by
 *   the same lookup table.
 * - It is symmetrical, i.e. it calculates current in both directions,
 *   facilitating a branch-free implementation.
 *
 * Rw in the circuit diagram above is a VCR (voltage controlled resistor),
 * as shown in the circuit diagram below.
 *
 *
 *                        Vdd
 *                           |
 *              Vdd         _|_
 *                 |    +---+ +---- Vw
 *                _|_   |
 *             +--+ +---o Vg
 *             |      __|__
 *             |      -----  Rw
 *             |      |   |
 *     vi -----o------+   +-------- vo
 *
 *
 * In order to calculalate the current through the VCR, its gate voltage
 * must be determined.
 *
 * Assuming triode mode and applying Kirchoff's current law, we get the
 * following equation for Vg:
 *
 *     u*Cox/2*W/L*((nVddt - Vg)^2 - (nVddt - vi)^2 + (nVddt - Vg)^2 - (nVddt - Vw)^2) = 0
 *     2*(nVddt - Vg)^2 - (nVddt - vi)^2 - (nVddt - Vw)^2 = 0
 *     (nVddt - Vg) = sqrt(((nVddt - vi)^2 + (nVddt - Vw)^2)/2)
 *
 *     Vg = nVddt - sqrt(((nVddt - vi)^2 + (nVddt - Vw)^2)/2)
 */
class Integrator6581 final : public Integrator
{
    friend class State;
    friend struct PicosidExport;    // picosid: the fixed-point filter's exporter

private:
    /// W/L of the "snake" (the fixed resistor beside the VCR), nominal * scale
    double wlSnake;

    /// nominal snake W/L (1/115)
    const double wlSnakeNominal;

#ifdef SLOPE_FACTOR
    // Slope factor n = 1/k
    // where k is the gate coupling coefficient
    // k = Cox/(Cox+Cdep) ~ 0.7 (depends on gate voltage)
    mutable double n;
#endif

    uint32_t nVddt_Vw_2;

    /// Vddt and Vth of the classic model (16 bit scale)
    const uint16_t nVddt;
    const uint16_t nVt;
    const uint16_t nVmin;

    /// Vddt and Vth moved by the Vth offset (Vddt may exceed the 16 bit
    /// scale; only used by solveVth)
    int32_t nVddtShifted;
    int32_t nVtShifted;

    /// Vth offset in normalized units (0 = classic model)
    int32_t nVthOffset;

    /// EXPERIMENT (2026-12-02): constant EKV slope factor n of the VCR,
    /// x1000 (1000 = classic model, n = 1). The pinch-off voltage is
    /// Vp = (Vg - Vth) / n: the gate moves the channel less than the source
    /// and drain do. From env RESIDFP_EXP_VCR_N (x1000). The Is scale
    /// (also proportional to n) is left out: a constant, like the VCR W/L.
    int32_t slopeMilli;

    /// rest voltage of the integrator input (op-amp working point 4.54 V)
    int32_t nVrest;

    /// last cutoff DAC voltage (to redo nVddt_Vw_2 when Vth moves)
    uint16_t lastVw;

    /// solveVth's effective gate voltage memo: the value depends on Vw, Vddt
    /// and Vgdt only (Vgdt stays in a narrow range while a sound plays).
    /// Direct-mapped by Vgdt and Vw; the key holds Vw, Vgdt and a generation
    /// that moves whenever Vddt changes, so a hit is always the same arithmetic.
    struct GateMemo { int64_t key; int32_t nVgEff; };
    // 256 KB; 4096 hit ~60 %, 16384 ~85 %, 65536 no better (a RESIDFP_SAMPLED build never clocks)
    static constexpr int GATE_MEMO_SIZE = SAMPLED_SHIFT ? 1 : 16384;
    mutable GateMemo gateMemo[GATE_MEMO_SIZE];
    mutable int64_t gateGen;
    mutable int32_t gateVddt;

    FilterModelConfig6581& fmc;

public:
    explicit Integrator6581(FilterModelConfig6581& new_fmc) :
        wlSnake(new_fmc.getWL_snake()),
        wlSnakeNominal(new_fmc.getWL_snake()),
#ifdef SLOPE_FACTOR
        n(1.4),
#endif
        nVddt_Vw_2(0),
        nVddt(new_fmc.getNormalizedValue(new_fmc.getVddt())),
        nVt(new_fmc.getNormalizedValue(new_fmc.getVth())),
        nVmin(new_fmc.getNVmin()),
        nVddtShifted(new_fmc.getNormalizedValue(new_fmc.getVddt())),
        nVtShifted(new_fmc.getNormalizedValue(new_fmc.getVth())),
        nVthOffset(0),
        slopeMilli(readSlope()),
        nVrest(new_fmc.getNormalizedValue(4.54)),
        lastVw(0),
        gateMemo{},
        gateGen(0),
        gateVddt(0),
        fmc(new_fmc) {}

    void setVw(uint16_t Vw)
    {
        lastVw = Vw;
        nVddt_Vw_2 = ((nVddt - Vw) * (nVddt - Vw)) >> 1;
    }

    /**
     * Threshold voltage offset (volts, 0 = classic model). One process
     * value for every transistor of the integrator: a higher Vth lowers
     * Vddt, so the snake (gate at Vdd) carries less current, and the VCR
     * gets less gate drive twice (its gate circuit hangs from Vddt and its
     * own channel needs Vg - Vth). Chips differ here; the snake's W/L is
     * mask geometry and the same on every chip of a revision.
     */
    void setVthOffset(double volts)
    {
        if (volts < -1.) volts = -1.;
        if (volts > 1.) volts = 1.;
        int32_t off = static_cast<int32_t>(volts * fmc.getN16() + (volts < 0 ? -0.5 : 0.5));
        if (nVt + off < 0) off = -static_cast<int32_t>(nVt);
        nVthOffset = off;
        nVddtShifted = static_cast<int32_t>(nVddt) - off;
        nVtShifted = static_cast<int32_t>(nVt) + off;
    }

    /**
     * Scale the snake W/L (1.0 = nominal 1/115). The snake carries the
     * integrator current when the VCR is nearly off, so it sets the floor of
     * the cutoff curve; chips differ here.
     */
    void setSnakeScale(double scale)
    {
        if (scale < 0.1) scale = 0.1;
        if (scale > 10.) scale = 10.;
        wlSnake = wlSnakeNominal * scale;
    }

    static int32_t readSlope()
    {
        const char* e = std::getenv("RESIDFP_EXP_VCR_N");
        const int v = e ? std::atoi(e) : 1000;
        return v < 500 ? 500 : (v > 3000 ? 3000 : v);
    }

    // in the header so the filter's per-cycle code can inline it (2026-12-13)
    inline int32_t solve(int32_t vi) const override
    {
        // Make sure Vgst>0 so we're not in subthreshold mode
        assert(vx < nVddt);

        // Check that transistor is actually in triode mode
        // Vds < Vgs - Vth
        assert(vi < nVddt);

        if ((nVthOffset != 0 || slopeMilli != 1000) && !ablation.fastSolve)
            return solveVth(vi);

        // "Snake" voltages for triode mode calculation.
        const uint32_t Vgst = nVddt - vx;
        const uint32_t Vgdt = nVddt - vi;

        const uint32_t Vgst_2 = Vgst * Vgst;
        const uint32_t Vgdt_2 = Vgdt * Vgdt;

        // "Snake" current, scaled by (1/m)*2^13*m*2^16*m*2^16*2^-15 = m*2^30.
        // The current factor is taken with 6 more bits (2^19, then >> 6): at
        // 2^13 it is only ~19 and truncated to an integer, so the snake current
        // (and with it FilterRange and the snake scale) moved in ~5 % steps.
        // 2^19 keeps it below 65536 (uint16) even at uCox 40, 330 pF caps and
        // snake x10 (~29000); the product needs 64 bits (~2^32).
        const int64_t n_I_snake64 = static_cast<int64_t>(fmc.getNormalizedCurrentFactor<19>(wlSnake))
            * (static_cast<int32_t>(Vgst_2 - Vgdt_2) >> 15);
        const int32_t n_I_snake = static_cast<int32_t>(n_I_snake64 >> 6);

        // VCR gate voltage.       // Scaled by m*2^16
        // Vg = Vddt - sqrt(((Vddt - Vw)^2 + Vgdt^2)/2)
        const int32_t nVg = static_cast<int32_t>(fmc.getVcr_nVg((nVddt_Vw_2 + (Vgdt_2 >> 1)) >> 16));
    #ifdef SLOPE_FACTOR
        const double nVp = static_cast<double>(nVg - nVt) / n; // Pinch-off voltage
        const int32_t kVgt = static_cast<int32_t>(nVp + 0.5) - nVmin;
    #else
        const int32_t kVgt = (nVg - nVt) - nVmin;
    #endif

        // VCR voltages for EKV model table lookup.
        const int32_t kVgt_Vs = (kVgt - vx) - INT16_MIN;
        assert((kVgt_Vs >= 0) && (kVgt_Vs <= UINT16_MAX));
        const int32_t kVgt_Vd = (kVgt - vi) - INT16_MIN;
        assert((kVgt_Vd >= 0) && (kVgt_Vd <= UINT16_MAX));

        // VCR current, scaled by m*2^15*2^15 = m*2^30
        const uint32_t If = static_cast<uint32_t>(fmc.getVcr_n_Ids_term(kVgt_Vs)) << 15;
        const uint32_t Ir = static_cast<uint32_t>(fmc.getVcr_n_Ids_term(kVgt_Vd)) << 15;
    #ifdef SLOPE_FACTOR
        const double iVcr = static_cast<double>(If - Ir);
        const int32_t n_I_vcr = static_cast<int32_t>(iVcr * n);
    #else
        const int32_t n_I_vcr = If - Ir;
    #endif

    #ifdef SLOPE_FACTOR
        // estimate new slope factor based on gate voltage
        constexpr double gamma = 1.0;   // body effect factor
        constexpr double phi = 0.8;     // bulk Fermi potential
        const double Vp = nVp / fmc.getN16();
        n = 1. + (gamma / (2. * std::sqrt(Vp + phi + 4. * fmc.getUt())));
        assert((n > 1.2) && (n < 1.8));
    #endif

        // Change in capacitor charge.
        lastI = n_I_snake + n_I_vcr;
        vc += charge(n_I_snake + n_I_vcr);

        // vx = g(vc)
        const int32_t tmp = (vc >> 15) - INT16_MIN;
        assert(tmp <= UINT16_MAX);
        vx = fmc.getOpampRev(tmp);

        // Return vo.
        return vx - (vc >> 14);
    }

private:
    int32_t solveVth(int32_t vi) const;
public:
};

} // namespace reSIDfp

#endif
