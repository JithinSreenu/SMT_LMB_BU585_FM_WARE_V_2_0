/******************************************************************************
 * @file    state_machine.h
 * @author  Jithin Sreenu
 ******************************************************************************/
#ifndef __STATE_MACHINE_H__
#define __STATE_MACHINE_H__

#include <stdint.h>

/*
 * Gait state machine â€” prosthetic leg phase detection (6-phase clinical).
 *
 * Two load cells (A0 = load cell 1, A1 = load cell 2) are combined into a
 * single force value (mode selectable). The state machine samples the cells
 * for N telemetry cycles, averages the window, then publishes ONE value set
 * (force, moment, state) to the telemetry packet. The window size N, the
 * combination mode, the moment arm and every phase range are
 * user-configurable at runtime via the CLI.
 *
 * Phase detection is FORCE-BAND + SEQUENCE based (all bands configurable):
 *   SWING        input in [sw_min, sw_max]                       (unloaded)
 *   PRE-SWING    input in [ps_min, ps_max]  AND mid-stance seen  (unloading)
 *   LOADING      input in [lo_min, lo_max]  AND no mid yet       (rising)
 *   MID-STANCE   input in [ms_min, ms_max]                       (peak load)
 *   TERMINAL-S   input in [lo_min, lo_max]  AND mid already seen (falling)
 *   STANCE       loaded (>= st_min) but outside all specific bands
 *
 * LOADING vs TERMINAL-STANCE share the same transition band â€” the SEQUENCE
 * (mid-stance peak seen or not within the current stance cycle) tells them
 * apart. Bands with gaps keep the previous state (hysteresis).
 *
 * The selected decision input is FORCE (default) or MOMENT via "set sinput".
 */

/* Gait states â€” codes match the telemetry app STATE_LABELS (6-phase clinical) */
#define SM_STATE_SWING              0   /* leg unloaded â€” moving forward    */
#define SM_STATE_STANCE             1   /* generic weight-bearing fallback  */
#define SM_STATE_LOADING            2   /* loading response, early stance   */
#define SM_STATE_MID_STANCE         3   /* full weight-bearing, single sup. */
#define SM_STATE_TERMINAL_STANCE    4   /* heel rise, weight shifts forward */
#define SM_STATE_PRE_SWING          5   /* unloading, preparing for swing   */

/* Load-cell / signal combination modes (configurable via "set lmode N") */
#define SM_COMBINE_SUM      0   /* force = cell1 + cell2   (total load)     */
#define SM_COMBINE_AVG      1   /* force = (cell1 + cell2) / 2              */
#define SM_COMBINE_MAX      2   /* force = max(cell1, cell2)                */
#define SM_COMBINE_MIN      3   /* force = min(cell1, cell2)                */
#define SM_COMBINE_DIRECT   4   /* production default: A0 (cell1) direct    */

/* Decision input (configurable via "set sinput N") */
#define SM_INPUT_FORCE      0   /* decide state from the combined force     */
#define SM_INPUT_MOMENT     1   /* decide state from the computed moment    */
#define SM_INPUT_FORCE_KNEE 2   /* decide state from force + knee angle     */

/* Moment calculation modes (configurable via "set mmode N").
   DIRECT reads A1 directly (mirrors production PA6 MOM_FLT); differential
   modes between A0/A1 remain selectable via CLI. */
#define SM_MOMENT_FORCE_ARM 0   /* moment = force x arm          (legacy)   */
#define SM_MOMENT_DIFF      1   /* moment = (v1 - v2) x arm      (signed)   */
#define SM_MOMENT_ABSDIFF   2   /* moment = |v1 - v2| x arm      (magnitude)*/
#define SM_MOMENT_DIRECT    3   /* production default: A1 (v2) direct       */

/* Defaults */
#define SM_DEFAULT_WINDOW       10    /* 10 cycles @ 1 kHz = 10 ms window   */
#define SM_DEFAULT_COMBINE_MODE SM_COMBINE_DIRECT
#define SM_DEFAULT_MOMENT_ARM   0.2f  /* moment arm in meters (M = F x d)   */
#define SM_DEFAULT_INPUT        SM_INPUT_FORCE
/* Phase ranges (volts on the decision input, checked in priority order).
   LOADING and TERMINAL-STANCE share the transition band [lo_min, lo_max] â€”
   the sequence (mid-stance seen this cycle or not) separates them. */
#define SM_DEFAULT_SWING_MIN    0.00f
#define SM_DEFAULT_SWING_MAX    0.20f
#define SM_DEFAULT_PRESWING_MIN 0.20f
#define SM_DEFAULT_PRESWING_MAX 0.45f
#define SM_DEFAULT_LOAD_MIN     0.45f
#define SM_DEFAULT_LOAD_MAX     0.80f
#define SM_DEFAULT_MID_MIN      0.80f
#define SM_DEFAULT_MID_MAX      3.40f
#define SM_DEFAULT_STANCE_MIN   0.50f /* generic STANCE fallback threshold  */
#define SM_DEFAULT_STANCE_MAX   3.40f /* kept for CLI compatibility         */

/* Knee angle bands (degrees) for FORCE_KNEE mode */
#define SM_DEFAULT_KNEE_SWING_MIN     30.0f
#define SM_DEFAULT_KNEE_SWING_MAX     90.0f
#define SM_DEFAULT_KNEE_PSW_MIN       10.0f
#define SM_DEFAULT_KNEE_PSW_MAX       40.0f
#define SM_DEFAULT_KNEE_LOAD_MIN      5.0f
#define SM_DEFAULT_KNEE_LOAD_MAX      25.0f
#define SM_DEFAULT_KNEE_MID_MIN       0.0f
#define SM_DEFAULT_KNEE_MID_MAX       15.0f
#define SM_DEFAULT_KNEE_TERM_MIN      5.0f
#define SM_DEFAULT_KNEE_TERM_MAX      25.0f
#define SM_DEFAULT_KNEE_PRE_MIN       15.0f
#define SM_DEFAULT_KNEE_PRE_MAX       50.0f

/* Public API ------------------------------------------------------------- */

/* Reset the window buffer and published values. Call once at boot after
   ADC_Manager_Init(). */
void     SM_Init(void);

/* Advance the state machine one cycle. Call every telemetry tick AFTER
   ADC_Poll(). Every N cycles the averaged force/moment/state is published
   to the telemetry packet via the SM_Get*() helpers. */
void     SM_Run(void);

/* Runtime configuration */
void     SM_SetWindowSize(uint8_t n);        /* 1..255                     */
void     SM_SetCombineMode(uint8_t mode);    /* SM_COMBINE_*               */
void     SM_SetMomentArm(float arm_m);       /* meters, > 0                */
void     SM_SetDecisionInput(uint8_t input); /* SM_INPUT_*                 */
void     SM_SetMomentMode(uint8_t mode);     /* SM_MOMENT_*                */
uint8_t  SM_GetMomentMode(void);

/* State range configuration (volts on the decision input) */
void     SM_SetSwingMin(float volts);         /* >= 0                       */
void     SM_SetSwingMax(float volts);         /* >= swing min               */
void     SM_SetPreSwingMin(float volts);      /* >= 0                       */
void     SM_SetPreSwingMax(float volts);      /* >= pre-swing min           */
void     SM_SetLoadingMin(float volts);       /* >= 0  (transition band)    */
void     SM_SetLoadingMax(float volts);       /* >= loading min             */
void     SM_SetMidStanceMin(float volts);     /* >= 0                       */
void     SM_SetMidStanceMax(float volts);     /* >= mid min                 */
void     SM_SetStanceMin(float volts);        /* >= 0  (generic fallback)   */
void     SM_SetStanceMax(float volts);        /* kept for CLI compatibility */

/* Knee angle range configuration (degrees) for FORCE_KNEE mode */
void     SM_SetKneeSwingMin(float deg);       /* >= 0                       */
void     SM_SetKneeSwingMax(float deg);       /* >= min                     */
void     SM_SetKneePreSwingMin(float deg);    /* >= 0                       */
void     SM_SetKneePreSwingMax(float deg);    /* >= min                     */
void     SM_SetKneeLoadingMin(float deg);     /* >= 0                       */
void     SM_SetKneeLoadingMax(float deg);     /* >= min                     */
void     SM_SetKneeMidStanceMin(float deg);   /* >= 0                       */
void     SM_SetKneeMidStanceMax(float deg);   /* >= min                     */
void     SM_SetKneeTerminalMin(float deg);    /* >= 0                       */
void     SM_SetKneeTerminalMax(float deg);    /* >= min                     */
void     SM_SetKneePreSwingMin2(float deg);   /* >= 0  (alias for PRE_SWING) */
void     SM_SetKneePreSwingMax2(float deg);   /* >= min                     */

/* Getters (published values, updated once per window) */
uint8_t  SM_GetWindowSize(void);
uint8_t  SM_GetCombineMode(void);
float    SM_GetMomentArm(void);
uint8_t  SM_GetDecisionInput(void);
float    SM_GetSwingMin(void);
float    SM_GetSwingMax(void);
float    SM_GetPreSwingMin(void);
float    SM_GetPreSwingMax(void);
float    SM_GetLoadingMin(void);
float    SM_GetLoadingMax(void);
float    SM_GetMidStanceMin(void);
float    SM_GetMidStanceMax(void);
float    SM_GetStanceMin(void);
float    SM_GetStanceMax(void);

/* Knee angle getters (degrees) */
float    SM_GetKneeSwingMin(void);
float    SM_GetKneeSwingMax(void);
float    SM_GetKneePreSwingMin(void);
float    SM_GetKneePreSwingMax(void);
float    SM_GetKneeLoadingMin(void);
float    SM_GetKneeLoadingMax(void);
float    SM_GetKneeMidStanceMin(void);
float    SM_GetKneeMidStanceMax(void);
float    SM_GetKneeTerminalMin(void);
float    SM_GetKneeTerminalMax(void);

float    SM_GetForce(void);                  /* combined force (volts)     */
float    SM_GetMoment(void);                 /* force x arm                */
uint8_t  SM_GetState(void);                  /* SM_STATE_*                 */
uint8_t  SM_GetProgress(void);               /* samples collected (0..N)   */

/* Print state machine status over UART (CLI "sm" command) */
void     SM_PrintStatus(void);

#endif