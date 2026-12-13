/******************************************************************************
 * @file    state_machine.c
 * @author  Jithin Sreenu
 ******************************************************************************/
#include "state_machine.h"
#include "adc_manager.h"
#include "main.h"
#include <stdio.h>
#include <stdbool.h>

/*
 * Gait state machine implementation.
 *
 * Pipeline per telemetry cycle (100 Hz):
 *   1. ADC_Poll() (done by the caller)
 *   2. Read load cell 1 (A0) and load cell 2 (A1) voltages
 *   3. Combine per-sample using the selected mode (sum / avg / max / min)
 *   4. Accumulate the combined sample in the window buffer
 *   5. Every N cycles: average the window -> ONE force value, moment =
 *      force x arm
 *   6. Phase decision on the selected input (force or moment) against the
 *      per-phase bands, with sequence awareness:
 *        SWING      -> input in [sw_min, sw_max]
 *        PRE-SWING  -> input in [ps_min, ps_max] AND mid-stance seen
 *        LOADING    -> input in [lo_min, lo_max] AND no mid-stance seen yet
 *        MID-STANCE -> input in [ms_min, ms_max]
 *        TERMINAL-S -> input in [lo_min, lo_max] AND mid-stance seen
 *        STANCE     -> loaded (>= st_min) but in no specific band
 *      Band gaps keep the previous state (hysteresis). LOADING vs
 *      TERMINAL-STANCE share the transition band; the mid-stance-seen flag
 *      (cleared on SWING) provides the sequence.
 *   7. Publish; the telemetry packet carries these values until the next
 *      window completes.
 *
 * On every state TRANSITION the master sends a state command frame to the
 * slave (see SLAVE_SendState in slave_comm.c). Any non-swing phase maps to
 * the slave's STANCE command (1); SWING maps to 0. The slave translates
 * SWING/STANCE into its own flexion/extension valve pulses (with its own
 * slew rate).
 */

/* Load cells (Arduino pins) */
#define SM_CELL1_CH   ADC_CH_FORCE     /* A0 = PC0 = IN1  - load cell 1 */
#define SM_CELL2_CH   ADC_CH_MOMENT    /* A1 = PC2 = IN3  - load cell 2 */

/* Max window = 255 cycles -> 255 x float = 1020 bytes (fine on 768 KB RAM) */
#define SM_MAX_WINDOW 255

/* Configuration (runtime-configurable via CLI) */
static uint8_t g_window     = SM_DEFAULT_WINDOW;
static uint8_t g_sm_mode   = SM_DEFAULT_COMBINE_MODE;
static float   g_arm        = SM_DEFAULT_MOMENT_ARM;
static uint8_t g_sinput     = SM_DEFAULT_INPUT;
static uint8_t g_mm_mode    = SM_MOMENT_DIRECT; /* production default: direct A1 moment */

/* Phase bands (volts on the decision input) */
static float   g_sw_min     = SM_DEFAULT_SWING_MIN;
static float   g_sw_max     = SM_DEFAULT_SWING_MAX;
static float   g_ps_min     = SM_DEFAULT_PRESWING_MIN;
static float   g_ps_max     = SM_DEFAULT_PRESWING_MAX;
static float   g_lo_min     = SM_DEFAULT_LOAD_MIN;
static float   g_lo_max     = SM_DEFAULT_LOAD_MAX;
static float   g_ms_min     = SM_DEFAULT_MID_MIN;
static float   g_ms_max     = SM_DEFAULT_MID_MAX;
static float   g_st_min     = SM_DEFAULT_STANCE_MIN;
static float   g_st_max     = SM_DEFAULT_STANCE_MAX;

/* Knee angle bands (degrees) for FORCE_KNEE mode */
static float   g_knee_sw_min  = SM_DEFAULT_KNEE_SWING_MIN;
static float   g_knee_sw_max  = SM_DEFAULT_KNEE_SWING_MAX;
static float   g_knee_ps_min  = SM_DEFAULT_KNEE_PSW_MIN;
static float   g_knee_ps_max  = SM_DEFAULT_KNEE_PSW_MAX;
static float   g_knee_lo_min  = SM_DEFAULT_KNEE_LOAD_MIN;
static float   g_knee_lo_max  = SM_DEFAULT_KNEE_LOAD_MAX;
static float   g_knee_ms_min  = SM_DEFAULT_KNEE_MID_MIN;
static float   g_knee_ms_max  = SM_DEFAULT_KNEE_MID_MAX;
static float   g_knee_term_min = SM_DEFAULT_KNEE_TERM_MIN;
static float   g_knee_term_max = SM_DEFAULT_KNEE_TERM_MAX;
static float   g_knee_pre_min  = SM_DEFAULT_KNEE_PRE_MIN;
static float   g_knee_pre_max  = SM_DEFAULT_KNEE_PRE_MAX;

/* Sequence flag: mid-stance peak seen within the current stance cycle */
static uint8_t g_mid_seen   = 0;

/* Window state */
static float   g_buf[SM_MAX_WINDOW];
static float   g_sum1 = 0.0f;   /* sum of cell 1 voltages in window */
static float   g_sum2 = 0.0f;   /* sum of cell 2 voltages in window */
static uint8_t g_count = 0;

/* Published values (updated once per window) */
static float   g_force  = 0.0f;
static float   g_moment = 0.0f;
static uint8_t g_state  = SM_STATE_SWING;

/* ------------------------------------------------------------------------ */

static float SM_Combine(float cell1, float cell2)
{
    switch (g_sm_mode)
    {
        case SM_COMBINE_DIRECT: return cell1;
        case SM_COMBINE_AVG:    return (cell1 + cell2) * 0.5f;
        case SM_COMBINE_MAX:    return (cell1 > cell2) ? cell1 : cell2;
        case SM_COMBINE_MIN:    return (cell1 < cell2) ? cell1 : cell2;
        case SM_COMBINE_SUM:
        default:                return cell1 + cell2;
    }
}

/* ------------------------------------------------------------------------ */
/* Moment calculation block — EDIT THIS FUNCTION to add/change formulas.
   v1, v2 are the window-averaged load-cell voltages (volts).
   force is the already-computed combined force (volts).
   g_arm is the configured lever arm (meters). */
static float SM_ComputeMoment(float v1, float v2, float force)
{
    switch (g_mm_mode)
    {
        case SM_MOMENT_DIRECT:    return v2;
        case SM_MOMENT_DIFF:      return (v1 - v2) * g_arm;
        case SM_MOMENT_ABSDIFF:   return fabsf(v1 - v2) * g_arm;
        case SM_MOMENT_FORCE_ARM:
        default:                  return force * g_arm;
    }
}

void SM_Init(void)
{
    g_count = 0;
    g_sum1  = 0.0f;
    g_sum2  = 0.0f;
    g_mid_seen = 0;
    g_force  = 0.0f;
    g_moment = 0.0f;
    g_state  = SM_STATE_SWING;
}

void SM_Run(void)
{
    float cell1 = ADC_GetVoltage(SM_CELL1_CH);
    float cell2 = ADC_GetVoltage(SM_CELL2_CH);

    g_buf[g_count] = SM_Combine(cell1, cell2);
    g_sum1 += cell1;
    g_sum2 += cell2;
    g_count++;

    if (g_count < g_window)
        return;

    /* Window complete: average -> one value */
    float sum = 0.0f;
    for (uint8_t i = 0; i < g_window; i++)
        sum += g_buf[i];
    g_force  = sum / (float)g_window;
    float avg_v1 = g_sum1 / (float)g_window;
    float avg_v2 = g_sum2 / (float)g_window;
    g_moment = SM_ComputeMoment(avg_v1, avg_v2, g_force);

    /* Read knee angle for FORCE_KNEE mode */
    float knee_angle = ADC_GetKneeAngle_deg();

    /* Reset sums for next window */
    g_sum1 = 0.0f;
    g_sum2 = 0.0f;

    /* Phase decision based on selected input mode */
    if (g_sinput == SM_INPUT_FORCE_KNEE)
    {
        /* Combined force + knee angle decision logic */
        bool in_sw   = (g_force >= g_sw_min && g_force <= g_sw_max)   && (knee_angle >= g_knee_sw_min && knee_angle <= g_knee_sw_max);
        bool in_ps   = (g_force >= g_ps_min && g_force <= g_ps_max)   && (knee_angle >= g_knee_ps_min && knee_angle <= g_knee_ps_max);
        bool in_lo   = (g_force >= g_lo_min && g_force <= g_lo_max)   && (knee_angle >= g_knee_lo_min && knee_angle <= g_knee_lo_max);
        bool in_ms   = (g_force >= g_ms_min && g_force <= g_ms_max)   && (knee_angle >= g_knee_ms_min && knee_angle <= g_knee_ms_max);
        bool in_term = (g_force >= g_lo_min && g_force <= g_lo_max)   && (knee_angle >= g_knee_term_min && knee_angle <= g_knee_term_max);
        bool in_pre  = (g_force >= g_ps_min && g_force <= g_ps_max)   && (knee_angle >= g_knee_pre_min && knee_angle <= g_knee_pre_max);
        bool in_st   = (g_force >= g_st_min);

        if (in_sw)
        {
            g_state = SM_STATE_SWING;
            g_mid_seen = 0;
        }
        else if (in_ps)
        {
            g_state = g_mid_seen ? SM_STATE_PRE_SWING : SM_STATE_SWING;
        }
        else if (in_lo)
        {
            g_state = g_mid_seen ? SM_STATE_TERMINAL_STANCE : SM_STATE_LOADING;
        }
        else if (in_ms)
        {
            g_state = SM_STATE_MID_STANCE;
            g_mid_seen = 1;
        }
        else if (in_term)
        {
            g_state = SM_STATE_TERMINAL_STANCE;
        }
        else if (in_pre)
        {
            g_state = SM_STATE_PRE_SWING;
        }
        else if (in_st)
        {
            g_state = SM_STATE_STANCE;
        }
        /* else: keep previous state (hysteresis) */
    }
    else
    {
        /* Original force/moment-only logic */
        float input = (g_sinput == SM_INPUT_MOMENT) ? g_moment : g_force;
        if (input >= g_sw_min && input <= g_sw_max)
        {
            g_state = SM_STATE_SWING;
            g_mid_seen = 0;
        }
        else if (input >= g_ps_min && input <= g_ps_max)
        {
            g_state = g_mid_seen ? SM_STATE_PRE_SWING : SM_STATE_SWING;
        }
        else if (input >= g_lo_min && input <= g_lo_max)
        {
            g_state = g_mid_seen ? SM_STATE_TERMINAL_STANCE : SM_STATE_LOADING;
        }
        else if (input >= g_ms_min && input <= g_ms_max)
        {
            g_state = SM_STATE_MID_STANCE;
            g_mid_seen = 1;
        }
        else if (input >= g_st_min)
        {
            g_state = SM_STATE_STANCE;
        }
    }

    g_count = 0;
}

/* ------------------------------------------------------------------------ */
/* Runtime configuration                                                     */
/* ------------------------------------------------------------------------ */

void SM_SetWindowSize(uint8_t n)
{
    if (n >= 1 && n <= SM_MAX_WINDOW)
    {
        g_window = n;
        g_count = 0;   /* restart the window so a size change is immediate */
    }
}

void SM_SetCombineMode(uint8_t mode)
{
    if (mode <= SM_COMBINE_DIRECT)
    {
        g_sm_mode = mode;
        g_count = 0;
    }
}

void SM_SetMomentArm(float arm_m)
{
    if (arm_m > 0.0f)
        g_arm = arm_m;
}

void SM_SetDecisionInput(uint8_t input)
{
    if (input <= SM_INPUT_FORCE_KNEE)
        g_sinput = input;
}

void SM_SetMomentMode(uint8_t mode)
{
    if (mode <= SM_MOMENT_DIRECT)
        g_mm_mode = mode;
}

uint8_t SM_GetMomentMode(void)
{
    return g_mm_mode;
}

void SM_SetSwingMin(float volts)
{
    if (volts >= 0.0f)
        g_sw_min = volts;
}

void SM_SetSwingMax(float volts)
{
    if (volts >= 0.0f && volts >= g_sw_min)
        g_sw_max = volts;
}

void SM_SetPreSwingMin(float volts)
{
    if (volts >= 0.0f)
        g_ps_min = volts;
}

void SM_SetPreSwingMax(float volts)
{
    if (volts >= 0.0f && volts >= g_ps_min)
        g_ps_max = volts;
}

void SM_SetLoadingMin(float volts)
{
    if (volts >= 0.0f)
        g_lo_min = volts;
}

void SM_SetLoadingMax(float volts)
{
    if (volts >= 0.0f && volts >= g_lo_min)
        g_lo_max = volts;
}

void SM_SetMidStanceMin(float volts)
{
    if (volts >= 0.0f)
        g_ms_min = volts;
}

void SM_SetMidStanceMax(float volts)
{
    if (volts >= 0.0f && volts >= g_ms_min)
        g_ms_max = volts;
}

void SM_SetStanceMin(float volts)
{
    if (volts >= 0.0f)
        g_st_min = volts;
}

void SM_SetStanceMax(float volts)
{
    if (volts >= 0.0f && volts >= g_st_min)
        g_st_max = volts;
}

/* Knee angle setters (degrees) */
void SM_SetKneeSwingMin(float deg)       { if (deg >= 0.0f) g_knee_sw_min = deg; }
void SM_SetKneeSwingMax(float deg)       { if (deg >= 0.0f && deg >= g_knee_sw_min) g_knee_sw_max = deg; }
void SM_SetKneePreSwingMin(float deg)    { if (deg >= 0.0f) g_knee_ps_min = deg; }
void SM_SetKneePreSwingMax(float deg)    { if (deg >= 0.0f && deg >= g_knee_ps_min) g_knee_ps_max = deg; }
void SM_SetKneeLoadingMin(float deg)     { if (deg >= 0.0f) g_knee_lo_min = deg; }
void SM_SetKneeLoadingMax(float deg)     { if (deg >= 0.0f && deg >= g_knee_lo_min) g_knee_lo_max = deg; }
void SM_SetKneeMidStanceMin(float deg)   { if (deg >= 0.0f) g_knee_ms_min = deg; }
void SM_SetKneeMidStanceMax(float deg)   { if (deg >= 0.0f && deg >= g_knee_ms_min) g_knee_ms_max = deg; }
void SM_SetKneeTerminalMin(float deg)    { if (deg >= 0.0f) g_knee_term_min = deg; }
void SM_SetKneeTerminalMax(float deg)    { if (deg >= 0.0f && deg >= g_knee_term_min) g_knee_term_max = deg; }
void SM_SetKneePreSwingMin2(float deg)   { if (deg >= 0.0f) g_knee_pre_min = deg; }
void SM_SetKneePreSwingMax2(float deg)   { if (deg >= 0.0f && deg >= g_knee_pre_min) g_knee_pre_max = deg; }

/* ------------------------------------------------------------------------ */
/* Getters                                                                   */
/* ------------------------------------------------------------------------ */

uint8_t SM_GetWindowSize(void)     { return g_window; }
uint8_t SM_GetCombineMode(void)    { return g_sm_mode; }
float   SM_GetMomentArm(void)      { return g_arm; }
uint8_t SM_GetDecisionInput(void)  { return g_sinput; }
float   SM_GetSwingMin(void)       { return g_sw_min; }
float   SM_GetSwingMax(void)       { return g_sw_max; }
float   SM_GetPreSwingMin(void)    { return g_ps_min; }
float   SM_GetPreSwingMax(void)    { return g_ps_max; }
float   SM_GetLoadingMin(void)     { return g_lo_min; }
float   SM_GetLoadingMax(void)     { return g_lo_max; }
float   SM_GetMidStanceMin(void)   { return g_ms_min; }
float   SM_GetMidStanceMax(void)   { return g_ms_max; }
float   SM_GetStanceMin(void)      { return g_st_min; }
float   SM_GetStanceMax(void)      { return g_st_max; }

/* Knee angle getters (degrees) */
float   SM_GetKneeSwingMin(void)      { return g_knee_sw_min; }
float   SM_GetKneeSwingMax(void)      { return g_knee_sw_max; }
float   SM_GetKneePreSwingMin(void)   { return g_knee_ps_min; }
float   SM_GetKneePreSwingMax(void)   { return g_knee_ps_max; }
float   SM_GetKneeLoadingMin(void)    { return g_knee_lo_min; }
float   SM_GetKneeLoadingMax(void)    { return g_knee_lo_max; }
float   SM_GetKneeMidStanceMin(void)  { return g_knee_ms_min; }
float   SM_GetKneeMidStanceMax(void)  { return g_knee_ms_max; }
float   SM_GetKneeTerminalMin(void)   { return g_knee_term_min; }
float   SM_GetKneeTerminalMax(void)   { return g_knee_term_max; }

float   SM_GetForce(void)          { return g_force; }
float   SM_GetMoment(void)         { return g_moment; }
uint8_t SM_GetState(void)          { return g_state; }
uint8_t SM_GetProgress(void)       { return g_count; }

/* ------------------------------------------------------------------------ */
/* Status print (CLI "sm")                                                   */
/* ------------------------------------------------------------------------ */

void SM_PrintStatus(void)
{
    char line[160];
    const char *mode_name;
    const char *input_name;
    const char *mmode_name;
    const char *state_name;

    switch (g_sm_mode)
    {
        case SM_COMBINE_DIRECT: mode_name = "DIRECT"; break;
        case SM_COMBINE_AVG:    mode_name = "AVG";    break;
        case SM_COMBINE_MAX:    mode_name = "MAX";    break;
        case SM_COMBINE_MIN:    mode_name = "MIN";    break;
        default:                mode_name = "SUM";    break;
    }

    switch (g_sinput)
    {
        case SM_INPUT_MOMENT:       input_name = "MOMENT";       break;
        case SM_INPUT_FORCE_KNEE:   input_name = "FORCE_KNEE";   break;
        default:                    input_name = "FORCE";        break;
    }

    switch (g_mm_mode)
    {
        case SM_MOMENT_DIRECT:    mmode_name = "DIRECT";    break;
        case SM_MOMENT_DIFF:      mmode_name = "DIFF";      break;
        case SM_MOMENT_ABSDIFF:   mmode_name = "ABSDIFF";   break;
        case SM_MOMENT_FORCE_ARM:
        default:                  mmode_name = "FORCE_ARM"; break;
    }

    switch (g_state)
    {
        case SM_STATE_LOADING:          state_name = "LOADING";          break;
        case SM_STATE_MID_STANCE:       state_name = "MID-STANCE";       break;
        case SM_STATE_TERMINAL_STANCE:  state_name = "TERMINAL-STANCE";  break;
        case SM_STATE_PRE_SWING:        state_name = "PRE-SWING";        break;
        case SM_STATE_STANCE:           state_name = "STANCE";           break;
        default:                        state_name = "SWING";            break;
    }

    sprintf(line, "State=%s input=%s mmode=%s Force=%umV Moment=%umVxM window=%u/%u mode=%s arm=%umM\r\n",
            state_name,
            input_name,
            mmode_name,
            (unsigned)(g_force * 1000.0f), (unsigned)(g_moment * 1000.0f),
            (unsigned)g_count, (unsigned)g_window,
            mode_name, (unsigned)(g_arm * 1000.0f));
    UART_SendString(line);

    sprintf(line, "Bands: SW[%umV..%umV] PS[%umV..%umV] LO/TS[%umV..%umV] MS[%umV..%umV] ST>=%umV\r\n",
            (unsigned)(g_sw_min * 1000.0f), (unsigned)(g_sw_max * 1000.0f),
            (unsigned)(g_ps_min * 1000.0f), (unsigned)(g_ps_max * 1000.0f),
            (unsigned)(g_lo_min * 1000.0f), (unsigned)(g_lo_max * 1000.0f),
            (unsigned)(g_ms_min * 1000.0f), (unsigned)(g_ms_max * 1000.0f),
            (unsigned)(g_st_min * 1000.0f));
    UART_SendString(line);

    if (g_sinput == SM_INPUT_FORCE_KNEE)
    {
        sprintf(line, "Knee:  SW[%.0f..%.0f] PS[%.0f..%.0f] LO[%.0f..%.0f] MS[%.0f..%.0f] TS[%.0f..%.0f] PR[%.0f..%.0f]\r\n",
                g_knee_sw_min, g_knee_sw_max,
                g_knee_ps_min, g_knee_ps_max,
                g_knee_lo_min, g_knee_lo_max,
                g_knee_ms_min, g_knee_ms_max,
                g_knee_term_min, g_knee_term_max,
                g_knee_pre_min, g_knee_pre_max);
        UART_SendString(line);
    }
}