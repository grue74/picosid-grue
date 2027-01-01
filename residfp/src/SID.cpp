/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2026 Leandro Nini <drfiemost@users.sourceforge.net>
 * Copyright 2007-2010 Antti Lankila
 * Copyright 2004 Dag Lem <resid@nimrod.no>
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

#define SID_CPP

#include "SID.h"

#include <algorithm>
#include <cstdlib>
#include <limits>

#include "array.h"
#include "Dac.h"
#include "Filter6581.h"
#include "Filter8580.h"
#include "Sampled.h"
#include "WaveformCalculator.h"
#include "resample/TwoPassSincResampler.h"
#include "resample/ZeroOrderResampler.h"
#include "resample/PassThrough.h"

namespace reSIDfp
{

Ablation ablation;

/**
 * 8580 envelope DAC, measured step by step on chips 15 and 23 (lab program 39, 2026-12-14),
 * level 255 = 1. Not an even staircase: near the top every other step goes the wrong way and
 * the lowest levels are up to 2.6x an ideal DAC. Level 0 = 0 (programs 46/47: silent).
 */
static const float envDAC8580[256] =
{
    0.000000f, 0.010295f, 0.014837f, 0.022881f, 0.022798f, 0.032900f, 0.034987f, 0.041091f,
    0.039907f, 0.049562f, 0.053435f, 0.058808f, 0.059756f, 0.066720f, 0.068486f, 0.073596f,
    0.073273f, 0.081247f, 0.085249f, 0.090462f, 0.092417f, 0.099079f, 0.101755f, 0.105097f,
    0.106762f, 0.113256f, 0.115664f, 0.119812f, 0.121859f, 0.126288f, 0.129725f, 0.133373f,
    0.136485f, 0.141393f, 0.145447f, 0.149933f, 0.152545f, 0.157039f, 0.161864f, 0.165065f,
    0.168957f, 0.172668f, 0.176321f, 0.180117f, 0.185034f, 0.187735f, 0.192098f, 0.196096f,
    0.201467f, 0.203393f, 0.208196f, 0.210590f, 0.215766f, 0.217783f, 0.221949f, 0.225690f,
    0.233335f, 0.233832f, 0.237737f, 0.240557f, 0.247380f, 0.248748f, 0.255408f, 0.259060f,
    0.267495f, 0.265446f, 0.269446f, 0.270416f, 0.277281f, 0.276205f, 0.281304f, 0.283068f,
    0.291943f, 0.289964f, 0.295009f, 0.295941f, 0.304231f, 0.303213f, 0.309685f, 0.312802f,
    0.324648f, 0.319283f, 0.322965f, 0.323512f, 0.333014f, 0.330934f, 0.337707f, 0.339600f,
    0.350524f, 0.346274f, 0.351966f, 0.353230f, 0.364352f, 0.361256f, 0.370039f, 0.373256f,
    0.387993f, 0.378947f, 0.382845f, 0.379682f, 0.389685f, 0.384546f, 0.392245f, 0.393861f,
    0.407321f, 0.398598f, 0.402801f, 0.402705f, 0.415910f, 0.411295f, 0.421464f, 0.423933f,
    0.442528f, 0.432118f, 0.436893f, 0.434681f, 0.447283f, 0.440663f, 0.450006f, 0.451243f,
    0.470151f, 0.460366f, 0.468375f, 0.467801f, 0.485110f, 0.480086f, 0.493751f, 0.497937f,
    0.513800f, 0.498190f, 0.502477f, 0.497824f, 0.512397f, 0.500871f, 0.509422f, 0.508085f,
    0.527700f, 0.514954f, 0.521465f, 0.518537f, 0.534426f, 0.525219f, 0.536625f, 0.538281f,
    0.561780f, 0.545276f, 0.551204f, 0.546276f, 0.562468f, 0.551965f, 0.562117f, 0.561945f,
    0.583621f, 0.569100f, 0.576882f, 0.574322f, 0.595208f, 0.585280f, 0.599285f, 0.601573f,
    0.629386f, 0.608395f, 0.612747f, 0.605565f, 0.623028f, 0.609052f, 0.620369f, 0.619217f,
    0.643076f, 0.624550f, 0.632640f, 0.628696f, 0.648547f, 0.637649f, 0.651672f, 0.653322f,
    0.682585f, 0.661099f, 0.667656f, 0.660016f, 0.680101f, 0.665416f, 0.678015f, 0.676650f,
    0.704855f, 0.685612f, 0.695180f, 0.689860f, 0.714766f, 0.702669f, 0.720933f, 0.724312f,
    0.760350f, 0.730823f, 0.736034f, 0.724243f, 0.744569f, 0.725242f, 0.736754f, 0.734312f,
    0.763671f, 0.739595f, 0.748779f, 0.741556f, 0.766282f, 0.749241f, 0.766097f, 0.766873f,
    0.802350f, 0.774495f, 0.780797f, 0.770711f, 0.794542f, 0.775649f, 0.791719f, 0.789493f,
    0.823221f, 0.798681f, 0.809592f, 0.803420f, 0.833535f, 0.818033f, 0.838377f, 0.840468f,
    0.882122f, 0.847472f, 0.853775f, 0.840503f, 0.866065f, 0.842837f, 0.858512f, 0.855576f,
    0.891069f, 0.862182f, 0.873173f, 0.864714f, 0.895328f, 0.875755f, 0.897311f, 0.897941f,
    0.942754f, 0.907492f, 0.916026f, 0.904475f, 0.934650f, 0.912022f, 0.931638f, 0.930482f,
    0.974219f, 0.942977f, 0.958530f, 0.950454f, 0.989380f, 0.969864f, 0.996989f, 1.000000f
};

constexpr unsigned int ENV_DAC_BITS = 8;
constexpr unsigned int OSC_DAC_BITS = 12;

/**
 * The waveform D/A converter introduces a DC offset in the signal
 * to the envelope multiplying D/A converter. The "zero" level of
 * the waveform D/A converter can be found as follows:
 *
 * Measure the "zero" voltage of voice 3 on the SID audio output
 * pin, routing only voice 3 to the mixer ($d417 = $0b, $d418 =
 * $0f, all other registers zeroed).
 *
 * Then set the sustain level for voice 3 to maximum and search for
 * the waveform output value yielding the same voltage as found
 * above. This is done by trying out different waveform output
 * values until the correct value is found, e.g. with the following
 * program:
 *
 *        lda #$08
 *        sta $d412
 *        lda #$0b
 *        sta $d417
 *        lda #$0f
 *        sta $d418
 *        lda #$f0
 *        sta $d414
 *        lda #$21
 *        sta $d412
 *        lda #$01
 *        sta $d40e
 *
 *        ldx #$00
 *        lda #$38        ; Tweak this to find the "zero" level
 * l      cmp $d41b
 *        bne l
 *        stx $d40e        ; Stop frequency counter - freeze waveform output
 *        brk
 *
 * The waveform output range is 0x000 to 0xfff, so the "zero"
 * level should ideally have been 0x800. In the measured chip, the
 * waveform output "zero" level was found to be 0x380 (i.e. $d41b
 * = 0x38) at an audio output voltage of 5.94V.
 *
 * With knowledge of the mixer op-amp characteristics, further estimates
 * of waveform voltages can be obtained by sampling the EXT IN pin.
 * From EXT IN samples, the corresponding waveform output can be found by
 * using the model for the mixer.
 *
 * Such measurements have been done on a chip marked MOS 6581R4AR
 * 0687 14, and the following results have been obtained:
 * * The full range of one voice is approximately 1.5V.
 * * The "zero" level rides at approximately 5.0V.
 *
 *
 * zero-x did the measuring on the 8580 (https://sourceforge.net/p/vice-emu/bugs/1036/#c5b3):
 * When it sits on basic from powerup it's at 4.72
 * Run 1.prg and check the output pin level.
 * Then run 2.prg and adjust it until the output level is the same...
 * 0x94-0xA8 gives me the same 4.72 1.prg shows.
 * On another 8580 it's 0x90-0x9C
 * Third chip 0x94-0xA8
 * Fourth chip 0x90-0xA4
 * On the 8580 that plays digis the output is 4.66 and 0x93 is the only value to reach that.
 * To me that seems as regular 8580s have somewhat wide 0-level range,
 * whereas that digi-compatible 8580 has it very narrow.
 * On my 6581R4AR has 0x3A as the only value giving the same output level as 1.prg
 *
 * NOTE: this needs more in-depth analysis.
 * There is no evidence in the schematics for a DC offset in the 8580
 * and it would make digis too loud.
 */
//@{
constexpr unsigned int OFFSET_6581 = 0x380;
constexpr unsigned int OFFSET_8580 = 0x9c0;
//@}


/**
 * Bus value stays alive for some time after each operation.
 * Values differs between chip models, the timings used here
 * are taken from VICE [1].
 * See also the discussion "How do I reliably detect 6581/8580 sid?" on CSDb [2].
 *
 *   Results from real C64 (testprogs/SID/bitfade/delayfrq0.prg):
 *
 *   (new SID) (250469/8580R5) (250469/8580R5)
 *   delayfrq0    ~7a000        ~108000
 *
 *   (old SID) (250407/6581)
 *   delayfrq0    ~01d00
 *
 * [1]: http://sourceforge.net/p/vice-emu/patches/99/
 * [2]: http://noname.c64.org/csdb/forums/?roomid=11&topicid=29025&showallposts=1
 */
//@{
constexpr int BUS_TTL_6581 = 0x01d00;
constexpr int BUS_TTL_8580 = 0xa2000;
//@}

// Clamp parameter in defined range
template<typename T, int min, int max>
T clamp(T param)
{
#ifdef HAVE_CXX17
     return std::clamp(param, (T)min, (T)max);
#else
     return std::max(std::min(param, (T)max), (T)min);
#endif
}

SID::SID(bool ownFilterConfig6581) :
    ownConfig6581(ownFilterConfig6581),
    config6581(ownFilterConfig6581 ? new FilterModelConfig6581()
                                   : FilterModelConfig6581::getInstance()),
    filter6581(new Filter6581(*config6581)),
    // a RESIDFP_SAMPLED build is for one 6581 profile: no room for the 8580's tables
    filter8580(SAMPLED_SHIFT ? nullptr : new Filter8580()),
    resampler(nullptr),
    offset_6581(OFFSET_6581),
    cws(AVERAGE),
    dacLeakage(1.0),
    dacSaturation(true),
    leak6581(0.),
    envLeak6581(1.),
    p(new Params())
{
    // defaults for the stored filter parameters (read by setFilter6581DacRatio)
    p->filterCurve6581 = 0.5;
    p->filterRange6581 = 0.5;
    p->filterCurve8580 = 0.5;
    p->caps6581 = CAPS470;

    voice[0].setOtherVoices(voice[2], voice[1]);
    voice[1].setOtherVoices(voice[0], voice[2]);
    voice[2].setOtherVoices(voice[1], voice[0]);

    setChipModel(SAMPLED_SHIFT ? MOS6581 : CSG8580);
    reset();
}

SID::~SID()
{
    delete filter6581;
    delete filter8580;
    delete p;
    if (ownConfig6581)
        delete config6581;
}

void SID::setFilter6581Curve(double filterCurve)
{
    p->filterCurve6581 = clamp<double, 0, 1>(filterCurve);
    filter6581->setFilterCurve(filterCurve);
}

void SID::setFilter6581Range(double adjustment)
{
    p->filterRange6581 = clamp<double, 0, 1>(adjustment);
    filter6581->setFilterRange(adjustment);
}

void SID::setFilter8580Curve(double filterCurve)
{
    p->filterCurve8580 = clamp<double, 0, 1>(filterCurve);
    if (filter8580) filter8580->setFilterCurve(filterCurve);
}

void SID::setFilter8580Resonance(double strength)
{
    FilterModelConfig8580::getInstance()->setChipResonance(strength);
}

void SID::setFilter8580SwitchDC(int dc)
{
    if (filter8580) filter8580->setSwitchDC(dc);
}

void SID::setFilter8580SampleLevel(int dc)
{
    if (filter8580) filter8580->setVolumeDC(dc);
}

void SID::enableFilter(bool enable)
{
    filter6581->enable(enable);
    if (filter8580) filter8580->enable(enable);
}

void SID::voiceSync(bool sync)
{
    if (sync)
    {
        // Synchronize the 3 waveform generators.
        for (int i = 0; i < 3; i++)
        {
            voice[i].wave()->synchronize();
        }
    }

    // Calculate the time to next voice sync
    nextVoiceSync = std::numeric_limits<int>::max();

    for (int i = 0; i < 3; i++)
    {
        WaveformGenerator* const wave = voice[i].wave();
        const unsigned int freq = wave->readFreq();

        if (wave->readTest() || freq == 0 || !voice[i].wave()->readFollowingVoiceSync())
        {
            continue;
        }

        const unsigned int accumulator = wave->readAccumulator();
        const unsigned int thisVoiceSync = ((0x7fffff - accumulator) & 0xffffff) / freq + 1;

        if (thisVoiceSync < nextVoiceSync)
        {
            nextVoiceSync = thisVoiceSync;
        }
    }
}

void SID::voiceDACs8580(float osc[4096], float env[256])
{
    {
        Dac dacBuilder(ENV_DAC_BITS);
        dacBuilder.kinkedDac(CSG8580, 1.0);
        const float top = static_cast<float>(dacBuilder.getOutput(255));
        for (unsigned int i = 0; i < (1 << ENV_DAC_BITS); i++)
            env[i] = envDAC8580[i] * top;
    }
    {
        Dac dacBuilder(OSC_DAC_BITS);
        dacBuilder.kinkedDac(CSG8580, 1.0);
        const double offset = dacBuilder.getOutput(0x800, false);
        for (unsigned int i = 0; i < (1 << OSC_DAC_BITS); i++)
            osc[i] = static_cast<float>(dacBuilder.getOutput(i, false) - offset);
    }
}

void SID::setChipModel(ChipModel new_model)
{
    switch (new_model)
    {
    case MOS6581:
        filter = filter6581;
        scaleFactor = 3;
        modelTTL = BUS_TTL_6581;
        break;

    case CSG8580:
        filter = filter8580;
        scaleFactor = 5;
        modelTTL = BUS_TTL_8580;
        break;

    default:
        RESIDFP_THROW(SIDError("Unknown chip type"));
    }

    model = new_model;

    // calculate waveform-related tables
    rc_matrix_t wavetables = WaveformCalculator::getInstance()->getWaveTable();
#ifdef RESIDFP_SAMPLED
    // picosid: a profile build never clocks the voices; the board keeps its own pulldowns,
    // and a second 40 KB table here didn't fit beside them (a switch faulted)
    rc_matrix_t pulldowntables;
#else
    rc_matrix_t pulldowntables = WaveformCalculator::getInstance()->buildPulldownTable(model, cws);
#endif

    // calculate envelope DAC table
    {
        Dac dacBuilder(ENV_DAC_BITS);
        dacBuilder.kinkedDac(model, dacLeakage);

        for (unsigned int i = 0; i < (1 << ENV_DAC_BITS); i++)
        {
            envDAC[i] = static_cast<float>(dacBuilder.getOutput(i));
        }
        // 8580: the measured envelope DAC (chips 15 + 23, 2026-12-14), relative to level 255
        if (model != MOS6581)
        {
            const float top = envDAC[255];
            for (int i = 0; i < 256; i++)
                envDAC[i] = envDAC8580[i] * top;
        }
        // 6581: level 0 scaled (the routed envelope-0 leak), the whole
        // table shifted with it
        if (model == MOS6581 && envLeak6581 != 1.)
        {
            const float d = envDAC[0] * static_cast<float>(1. - envLeak6581);
            for (unsigned int i = 0; i < (1 << ENV_DAC_BITS); i++)
                envDAC[i] -= d;
        }
    }

    // calculate oscillator DAC table
    const bool is6581 = model == MOS6581;
    // the MDAC saturation cubic of the 6581 waveform DAC (a level-
    // independent H2 of about -28 dB on a triangle, before the envelope):
    // setWaveDacSaturation(), or forced off with RESIDFP_EXP_NOSAT=1 (the
    // fit tools' switch, 2026-12-02)
    const char* eNoSat = std::getenv("RESIDFP_EXP_NOSAT");
    const bool saturate = is6581 && dacSaturation && !(eNoSat && eNoSat[0] == '1');

    {
        Dac dacBuilder(OSC_DAC_BITS);
        dacBuilder.kinkedDac(model, dacLeakage);

        const double offset = dacBuilder.getOutput(is6581 ? offset_6581 : 0x800, saturate);

        for (unsigned int i = 0; i < (1 << OSC_DAC_BITS); i++)
        {
            const double dacValue = dacBuilder.getOutput(i, saturate);
            oscDAC[i] = static_cast<float>(dacValue - offset);
        }
    }

    // set voice tables
    for (int i = 0; i < 3; i++)
    {
        voice[i].setEnvDAC(envDAC);
        voice[i].setWavDAC(oscDAC);
        voice[i].wave()->setModel(is6581);
        voice[i].wave()->setWaveformModels(wavetables);
        voice[i].wave()->setPulldownModels(pulldowntables);
    }

    setLeak6581(leak6581);      // its scale follows the envelope DAC

    // 8580: routed voices leak into the mixer whatever their envelope (Golem's filtered pulse:
    // the chips' 2-6 kHz stays while the note fades 30 dB); unrouted ones don't (silent at
    // envelope 0, lab program 47)
    if (!is6581)
    {
        if (filter8580) filter8580->setChipLeak();
    }

    // output noise: the 8580 at the chips' own noise floor (level 5 was 12 dB above it)
    setNoiseLevel(is6581 ? 5 : 3);

    filter->restart();
}

void SID::setCombinedWaveforms(CombinedWaveforms new_cws)
{
    switch (new_cws)
    {
    case AVERAGE:
    case WEAK:
    case STRONG:
        break;

    default:
        RESIDFP_THROW(SIDError("Unknown combined waveforms type"));
    }

    cws = new_cws;

    // rebuild waveform-related tables
#ifdef RESIDFP_SAMPLED
    rc_matrix_t pulldowntables;     // picosid: as in setChipModel
#else
    rc_matrix_t pulldowntables = WaveformCalculator::getInstance()->buildPulldownTable(model, cws);
#endif

    for (int i = 0; i < 3; i++)
    {
        voice[i].wave()->setPulldownModels(pulldowntables);
    }
}

void SID::reset()
{
    for (int i = 0; i < 3; i++)
    {
        voice[i].reset();
    }

    filter6581->reset();
    if (filter8580) filter8580->reset();
    externalFilter.reset();

    if (resampler.get())
    {
        resampler->reset();
    }

    busValue = 0;
    busValueTtl = 0;
    voiceSync(false);
}

void SID::input(int value)
{
    filter6581->input(value);
    if (filter8580) filter8580->input(value);
}

uint8_t SID::peek(int offset) const
{
    switch (offset)
    {
    case 0x19: // X value of paddle
        return paddleX;

    case 0x1a: // Y value of paddle
        return paddleY;

    case 0x1b: // Voice #3 waveform output
        return voice[2].wave()->readOSC();

    case 0x1c: // Voice #3 ADSR output
        return voice[2].envelope()->readENV();

    default:
        return busValue;
    }
}

uint8_t SID::read(int offset)
{
    switch (offset)
    {
    case 0x19: // X value of paddle
        busValue = paddleX;
        busValueTtl = modelTTL;
        break;

    case 0x1a: // Y value of paddle
        busValue = paddleY;
        busValueTtl = modelTTL;
        break;

    case 0x1b: // Voice #3 waveform output
        busValue = voice[2].wave()->readOSC();
        busValueTtl = modelTTL;
        break;

    case 0x1c: // Voice #3 ADSR output
        busValue = voice[2].envelope()->readENV();
        busValueTtl = modelTTL;
        break;

    default:
        // Reading from a write-only or non-existing register
        // makes the bus discharge faster.
        // Emulate this by halving the residual TTL.
        busValueTtl /= 2;
        break;
    }

    return busValue;
}

void SID::write(int offset, uint8_t value)
{
    if (unlikely(ablation.fixedWrite != nullptr))
        ablation.fixedWrite(offset, value);
    busValue = value;
    busValueTtl = modelTTL;

    switch (offset)
    {
    case 0x00: // Voice #1 frequency (Low-byte)
        voice[0].wave()->writeFREQ_LO(value);
        break;

    case 0x01: // Voice #1 frequency (High-byte)
        voice[0].wave()->writeFREQ_HI(value);
        break;

    case 0x02: // Voice #1 pulse width (Low-byte)
        voice[0].wave()->writePW_LO(value);
        break;

    case 0x03: // Voice #1 pulse width (bits #8-#15)
        voice[0].wave()->writePW_HI(value);
        break;

    case 0x04: // Voice #1 control register
        voice[0].writeCONTROL_REG(value);
        break;

    case 0x05: // Voice #1 Attack and Decay length
        voice[0].envelope()->writeATTACK_DECAY(value);
        break;

    case 0x06: // Voice #1 Sustain volume and Release length
        voice[0].envelope()->writeSUSTAIN_RELEASE(value);
        break;

    case 0x07: // Voice #2 frequency (Low-byte)
        voice[1].wave()->writeFREQ_LO(value);
        break;

    case 0x08: // Voice #2 frequency (High-byte)
        voice[1].wave()->writeFREQ_HI(value);
        break;

    case 0x09: // Voice #2 pulse width (Low-byte)
        voice[1].wave()->writePW_LO(value);
        break;

    case 0x0a: // Voice #2 pulse width (bits #8-#15)
        voice[1].wave()->writePW_HI(value);
        break;

    case 0x0b: // Voice #2 control register
        voice[1].writeCONTROL_REG(value);
        break;

    case 0x0c: // Voice #2 Attack and Decay length
        voice[1].envelope()->writeATTACK_DECAY(value);
        break;

    case 0x0d: // Voice #2 Sustain volume and Release length
        voice[1].envelope()->writeSUSTAIN_RELEASE(value);
        break;

    case 0x0e: // Voice #3 frequency (Low-byte)
        voice[2].wave()->writeFREQ_LO(value);
        break;

    case 0x0f: // Voice #3 frequency (High-byte)
        voice[2].wave()->writeFREQ_HI(value);
        break;

    case 0x10: // Voice #3 pulse width (Low-byte)
        voice[2].wave()->writePW_LO(value);
        break;

    case 0x11: // Voice #3 pulse width (bits #8-#15)
        voice[2].wave()->writePW_HI(value);
        break;

    case 0x12: // Voice #3 control register
        voice[2].writeCONTROL_REG(value);
        break;

    case 0x13: // Voice #3 Attack and Decay length
        voice[2].envelope()->writeATTACK_DECAY(value);
        break;

    case 0x14: // Voice #3 Sustain volume and Release length
        voice[2].envelope()->writeSUSTAIN_RELEASE(value);
        break;

    case 0x15: // Filter cut off frequency (bits #0-#2)
        filter6581->writeFC_LO(value);
        if (filter8580) filter8580->writeFC_LO(value);
        break;

    case 0x16: // Filter cut off frequency (bits #3-#10)
        filter6581->writeFC_HI(value);
        if (filter8580) filter8580->writeFC_HI(value);
        break;

    case 0x17: // Filter control
        filter6581->writeRES_FILT(value);
        if (filter8580) filter8580->writeRES_FILT(value);
        break;

    case 0x18: // Volume and filter modes
        filter6581->writeMODE_VOL(value);
        if (filter8580) filter8580->writeMODE_VOL(value);
        break;

    default:
        break;
    }

    // Update voicesync just in case.
    voiceSync(false);
}

void SID::setSamplingParameters(double clockFrequency, SamplingMethod method, double samplingFrequency)
{
    externalFilter.setClockFrequency(clockFrequency);

    switch (method)
    {
    case DECIMATE:
        resampler.reset(new ZeroOrderResampler(clockFrequency, samplingFrequency));
        break;

    case RESAMPLE:
        resampler.reset(TwoPassSincResampler::create(clockFrequency, samplingFrequency));
        break;

    case NONE:
        resampler.reset(new PassThrough());
        break;

    default:
        RESIDFP_THROW(SIDError("Unknown sampling method"));
    }

    p->method = method;
    p->samplingFrequency = samplingFrequency;
}

void SID::clockDigital(unsigned int cycles)
{
    ageBusValue(cycles);

    while (cycles != 0)
    {
        int delta_t = std::min(nextVoiceSync, cycles);

        if (delta_t > 0)
        {
            for (int i = 0; i < delta_t; i++)
            {
                clockWaveGen();
                clockEnvGen();

                voice[0].wave()->output();
                voice[1].wave()->output();
                voice[2].wave()->output();
            }

            cycles -= delta_t;
            nextVoiceSync -= delta_t;
        }

        if (nextVoiceSync == 0)
        {
            voiceSync(true);
        }
    }
}

void SID::clockSilent(unsigned int cycles)
{
    ageBusValue(cycles);

    while (cycles != 0)
    {
        int delta_t = std::min(nextVoiceSync, cycles);

        if (delta_t > 0)
        {
            for (int i = 0; i < delta_t; i++)
            {
                // clock waveform generators (can affect OSC3)
                clockWaveGen();

                voice[0].wave()->output();
                voice[1].wave()->output();
                voice[2].wave()->output();

                // clock ENV3 only
                voice[2].envelope()->clock();
            }

            cycles -= delta_t;
            nextVoiceSync -= delta_t;
        }

        if (nextVoiceSync == 0)
        {
            voiceSync(true);
        }
    }
}

void SID::setPaddle(uint8_t x, uint8_t y)
{
    paddleX = x;
    paddleY = y;
}

void SID::setDacLeakage(double level)
{
    dacLeakage = clamp<double, 0, 1>(level);
    setChipModel(model);
}

void SID::setOffset6581(double offset)
{
    // TODO determine a reasonable range
    offset_6581 = 0x380 + static_cast<unsigned int>((1. - clamp<double, 0, 1>(offset)) * 0x200);
    setChipModel(model);
}

void SID::setOffset6581Value(unsigned int value)
{
    if (value > 0xfff)
        value = 0xfff;
    if (value == offset_6581)
        return;
    offset_6581 = value;
    setChipModel(model);
}

void SID::setWaveDacSaturation(bool enable)
{
    if (enable == dacSaturation)
        return;
    dacSaturation = enable;
    setChipModel(model);
}

void SID::setFilter6581CurveShape(const double* millivolts)
{
    filter6581->setCurveShape(millivolts);
}

void SID::estimate6581Cutoffs(const unsigned int* fcs, int count, double clockFrequency, double* hz) const
{
    filter6581->estimateCutoffs(fcs, count, clockFrequency, hz);
}

void SID::setDCBRes(double res)
{
    externalFilter.setExtResistance(clamp<double, 0, 1>(res));
}

void SID::set6581caps(CapsType type)
{
    p->caps6581 = type;
    filter6581->setCaps(type);
}

void SID::setFilter6581DacRatio(double ratio)
{
    config6581->setDacRatio(ratio);
    filter6581->setFilterCurve(p->filterCurve6581);
}

void SID::setFilter6581DacSlope(double slope)
{
    config6581->setDacSlope(slope);
    filter6581->setFilterCurve(p->filterCurve6581);
}

void SID::setFilterResonanceStrength(double strength)
{
    config6581->setResonanceStrength(strength);
    // the 8580 config is always shared: a chip with its own (6581) profile
    // leaves it to the others
    if (!ownConfig6581 && filter8580)
        FilterModelConfig8580::getInstance()->setResonanceStrength(strength);
}

void SID::setFilter6581OpampGain(double gain)
{
    config6581->setOpampGain(gain);
}

void SID::setFilter6581OutputStage(double volumeDiv, double kR, double gamma)
{
    config6581->setOutputStage(volumeDiv, kR, gamma);
}

void SID::setFilter6581OpampLoad(double strength)
{
    filter6581->setOpampLoad(strength);
}

void SID::setLeak6581(double level)
{
    leak6581 = level;
    // the shape: leak test v2 (2026-12-04), the main test's routed steps and
    // leak tests v3/v4 (routed voices, 2026-12-05), fitted on the fork's chip
    // recordings
    filter6581->setLeak(0.0057 * level, -0.00079 * level, 0.80f, 0.74f, 0.84f, 0.31f);
}

void SID::setEnvLeak6581(double scale)
{
    if (scale == envLeak6581)
        return;
    envLeak6581 = scale;
    setChipModel(model);
}

void SID::setFilter6581SummerSpread(double strength)
{
    filter6581->setSummerSpread(strength);
}

void SID::setFilter6581MixerSpread(double strength)
{
    filter6581->setMixerSpread(strength);
}

void SID::setFilter6581VoiceRange(double scale)
{
    config6581->setVoiceRange(scale);
}

void SID::setFilter6581VoiceDC(double offset)
{
    config6581->setVoiceDC(offset);
}

void SID::setFilter6581SwitchDC(int dc)
{
    filter6581->setSwitchDC(dc);
}

void SID::setFilter6581SummerShift(double volts)
{
    config6581->setSummerShift(volts);
}

void SID::setFilter6581SnakeScale(double scale)
{
    filter6581->setSnakeScale(scale);
}

void SID::picosidDecimateTables(int step)
{
    config6581->picosidDecimateTables6581(step);
}

void SID::setFilter6581VthOffset(double volts)
{
    filter6581->setVthOffset(volts);
}

void SID::setFilter6581ResonanceQ(double q)
{
    filter6581->setResonanceQ(q);
}

void SID::setFilterCapacitors(double c1, double c2)
{
    filter6581->setCapacitors(c1, c2);
    if (filter8580) filter8580->setCapacitors(c1, c2);
}

void SID::enableStrongPS(bool enable)
{
    for (int i = 0; i < 3; i++)
        voice[i].wave()->setStrongPS(enable);
}

void SID::setNoiseLevel(int level)
{
    m_noise.setLevel(clamp<int, 0, 8>(level));
}

} // namespace reSIDfp
