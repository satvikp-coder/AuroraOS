/*
 * kernel/include/power_policy.h - Pure-logic mobile thermal and battery policy
 * integrated with Aura/Qwen3 load shedding (Issue #313).
 *
 * Physical MT6357 PMIC / charger / thermal-zone MMIO remains unverified on
 * SM-E045F; this module provides deterministic, host-tested policy evaluation
 * over caller-supplied telemetry.
 */
#ifndef AURORA_POWER_POLICY_H
#define AURORA_POWER_POLICY_H

#include <model_shed.h>
#include <stdint.h>

enum thermal_zone_level {
    THERMAL_NORMAL   = 0, /* < 45 C */
    THERMAL_WARM     = 1, /* 45..59 C */
    THERMAL_HOT      = 2, /* 60..74 C: shed local LLM */
    THERMAL_CRITICAL = 3  /* >= 75 C: shed LLM + suspend-only advisory */
};

enum ai_power_mode {
    AI_POWER_FULL      = 0, /* full local Qwen3 inference allowed */
    AI_POWER_THROTTLED = 1, /* warm/low-battery: cap tokens / prefer fast path */
    AI_POWER_SHED      = 2, /* hot/critical battery: unload model, Aura deterministic only */
    AI_POWER_CRITICAL  = 3  /* thermal emergency: refuse non-essential workloads */
};

struct power_telemetry {
    int32_t temp_mc;       /* SoC/skin temperature in millidegrees Celsius */
    uint8_t battery_pct;   /* 0..100 */
    uint8_t charging;      /* 1 if external charger connected */
    uint8_t telemetry_ok;  /* 1 if readings came from a valid sensor; 0 -> fail-safe */
};

struct power_decision {
    enum thermal_zone_level thermal;
    enum ai_power_mode ai_mode;
    uint32_t max_tokens_cap;
    int shed_model;
};

void power_policy_eval(const struct power_telemetry *tel, struct power_decision *out);
int power_policy_apply(const struct power_telemetry *tel, struct ms_tracker *ms,
                       ms_unload_fn unload_fn, void *unload_ctx,
                       struct power_decision *out);

#endif /* AURORA_POWER_POLICY_H */
