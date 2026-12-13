/******************************************************************************
 * @file    fir_filter.c
 * @author  Jithin Sreenu
 ******************************************************************************/
/*
 * FILE: fir_filter.c
 *
 * Finite Impulse Response (FIR) low-pass filter module for ADC sensor data.
 * Uses Hamming window for coefficient design.
 *
 * ARCHITECTURE:
 *   Direct-form convolution: y[n] = sum(h[k] * x[n-k]) for k = 0..N-1
 *   Circular delay line avoids shifting samples on each update
 *   Symmetric coefficients (linear phase) when designed via FIR_DesignLP
 *
 * CPU IMPACT: 51 taps x 3 channels x 32 samples = ~425k MACs/sec @ 160 MHz
 *   This is about 3% CPU utilization.
 *
 * DEPENDENCIES:
 *   math.h — sinf(), cosf() for Hamming window coefficient generation
 *   Linker flag: -lm required (already in Debug/makefile)
 */

#include "fir_filter.h"
#include <math.h>

/*
 * FIR_Init — Initialise a FIR filter with pre-computed coefficients
 * INPUTS:  fir=uninitialised struct, coeffs[]=coefficients, taps=count
 * EFFECT:  Copies coefficients and zeros the delay line
 * USE:     When coefficients are generated offline (e.g. Python script)
 */
void FIR_Init(FIRFilter_t *fir, const float *coeffs, uint16_t taps)
{
    if (taps > FIR_MAX_TAPS) taps = FIR_MAX_TAPS;
    fir->taps = taps;
    fir->idx  = 0;

    for (uint16_t i = 0; i < taps; i++)
    {
        fir->coeffs[i] = coeffs[i];
        fir->delay[i]  = 0.0f;
    }
}

/*
 * FIR_DesignLP — Generate low-pass FIR coefficients using Hamming window
 * INPUTS:  fir=struct to populate, fs=sampling freq (Hz), fc=cutoff (Hz),
 *          taps=desired count (forced to odd)
 * ALGORITHM:
 *   1. Normalised cutoff: wc = 2*pi*fc/fs
 *   2. Ideal LP: h[n] = sin(wc*n)/(pi*n), h[0] = wc/pi
 *   3. Hamming window: w[n] = 0.54 - 0.46*cos(2*pi*n/(N-1))
 *   4. h[n] = ideal[n] * w[n]
 * NOTE: -6 dB cutoff may differ from fc for small tap counts.
 *       Transition bandwidth approx. 3.3 * fs / taps (Hz).
 *       Guards: fs must be > 0, fc clamped to < fs/2 (Nyquist).
 */
void FIR_DesignLP(FIRFilter_t *fir, float fs, float fc, uint16_t taps)
{
    if (taps > FIR_MAX_TAPS) taps = FIR_MAX_TAPS;
    if (taps % 2 == 0) taps++;
    fir->taps = taps;
    fir->idx  = 0;

    if (fs <= 0.0f) fs = 1.0f;
    if (fc >= fs * 0.5f) fc = fs * 0.49f;
    float wc = 2.0f * 3.14159265f * fc / fs;
    int16_t half = (int16_t)(taps / 2);

    for (int16_t n = -half; n <= half; n++)
    {
        float val;
        if (n == 0)
            val = wc / 3.14159265f;
        else
            val = sinf(wc * (float)n) / (3.14159265f * (float)n);

        float hamming = 0.54f - 0.46f * cosf(2.0f * 3.14159265f * ((float)(n + half) / (float)(taps - 1)));
        val *= hamming;

        uint16_t i = (uint16_t)(n + half);
        fir->coeffs[i] = val;
        fir->delay[i]  = 0.0f;
    }
}

/*
 * FIR_Update — Process one new sample through the filter
 * INPUTS:   fir=initialised struct, input=new ADC sample (float)
 * RETURNS:  Filtered output value (float)
 * ALGORITHM: 1. Write input at current circular index  2. Advance index
 *            3. Convolve: sum(coeffs[k] * delay_line[(index + k) % numTaps])
 */
float FIR_Update(FIRFilter_t *fir, float input)
{
    fir->delay[fir->idx] = input;

    float sum = 0.0f;
    uint16_t j = fir->idx;

    for (uint16_t i = 0; i < fir->taps; i++)
    {
        sum += fir->coeffs[i] * fir->delay[j];
        if (j == 0)
            j = fir->taps - 1;
        else
            j--;
    }

    fir->idx = (fir->idx + 1) % fir->taps;
    return sum;
}

/*
 * FIR_Clear — Reset filter state (zero the delay line)
 * Use after changing coefficients or after a long pause in sampling
 * to avoid transients from stale delay-line data.
 */
void FIR_Clear(FIRFilter_t *fir)
{
    for (uint16_t i = 0; i < fir->taps; i++)
        fir->delay[i] = 0.0f;
}
