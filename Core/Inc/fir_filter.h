/******************************************************************************
 * @file    fir_filter.h
 * @author  Jithin Sreenu
 ******************************************************************************/
/*
 * FILE: fir_filter.h
 * FIR digital filter module for real-time sensor data processing.
 *
 * USAGE:
 *   1. Create FIRFilter_t instance per channel
 *   2. FIR_DesignLP() to generate coefficients
 *   3. FIR_Update() on each new sample
 *   4. FIR_Clear() to reset delay line
 *
 * MAX TAPS: FIR_MAX_TAPS = 65 (odd for linear phase)
 */

#ifndef __FIR_FILTER_H__
#define __FIR_FILTER_H__

#include <stdint.h>

/* ========================================================================== */
/* CONFIGURATION                                                              */
/* ========================================================================== */
#define FIR_MAX_TAPS    65      /* Maximum filter order + 1                    */
                                 /* Increasing this allows sharper cutoffs      */
                                 /* at the cost of more RAM and CPU per update */

/*
 * FIR FILTER INSTANCE STRUCTURE
 * FIELDS:  coeffs[] â€” coefficients (h[n])
 *           delay[] â€” circular delay line (x[n-k])
 *           taps    â€” number of taps in use
 *           idx     â€” write position in delay line
 */
typedef struct {
    float  coeffs[FIR_MAX_TAPS];
    float  delay[FIR_MAX_TAPS];
    uint16_t taps;
    uint16_t idx;
} FIRFilter_t;

/* ========================================================================== */
/* PUBLIC API                                                                 */
/* ========================================================================== */

/* Initialise with pre-computed coefficients (copy from const array) */
void   FIR_Init(FIRFilter_t *fir, const float *coeffs, uint16_t taps);

/* Design a Hamming-window low-pass filter at runtime */
/*   fs = sampling frequency (Hz), fc = cutoff frequency (Hz) */
void   FIR_DesignLP(FIRFilter_t *fir, float fs, float fc, uint16_t taps);

/* Process one input sample, returns the filtered output */
float  FIR_Update(FIRFilter_t *fir, float input);

/* Reset delay line to zero (clears filter state) */
void   FIR_Clear(FIRFilter_t *fir);

#endif
