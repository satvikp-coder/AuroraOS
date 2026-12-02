/*
 * kernel/proc/power_policy.c - Deterministic thermal & battery policy
 * evaluation and model_shed enforcement (Issue #313).
 */
#include <power_policy.h>

static enum thermal_zone_level classify_temp(int32_t temp_mc)
{
    if (temp_mc >= 75000) return THERMAL_CRITICAL;
    if (temp_mc >= 60000) return THERMAL_HOT;
    if (temp_mc >= 45000) return THERMAL_WARM;
    return THERMAL_NORMAL;
}

void power_policy_eval(const struct power_telemetry *tel, struct power_decision *out)
{
    if (!out) return;
    if (!tel || !tel->telemetry_ok) {
        /* Fail-safe: unknown sensor state throttles AI but keeps deterministic Aura alive. */
        out->thermal = THERMAL_WARM;
        out->ai_mode = AI_POWER_THROTTLED;
        out->max_tokens_cap = 16u;
        out->shed_model = 0;
        return;
    }

    enum thermal_zone_level tl = classify_temp(tel->temp_mc);
    out->thermal = tl;

    if (tl == THERMAL_CRITICAL) {
        out->ai_mode = AI_POWER_CRITICAL;
        out->max_tokens_cap = 0u;
        out->shed_model = 1;
        return;
    }

    if (tl == THERMAL_HOT || (!tel->charging && tel->battery_pct <= 5u)) {
        out->ai_mode = AI_POWER_SHED;
        out->max_tokens_cap = 0u;
        out->shed_model = 1;
        return;
    }

    if (tl == THERMAL_WARM || (!tel->charging && tel->battery_pct <= 15u)) {
        out->ai_mode = AI_POWER_THROTTLED;
        out->max_tokens_cap = 16u;
        out->shed_model = 0;
        return;
    }

    out->ai_mode = AI_POWER_FULL;
    out->max_tokens_cap = 64u;
    out->shed_model = 0;
}

int power_policy_apply(const struct power_telemetry *tel, struct ms_tracker *ms,
                       ms_unload_fn unload_fn, void *unload_ctx,
                       struct power_decision *out)
{
    struct power_decision dec;
    power_policy_eval(tel, &dec);
    if (out) *out = dec;

    if (!ms) return -1;
    if (dec.shed_model && ms->state == MS_RESIDENT) {
        if (unload_fn) unload_fn(unload_ctx);
        ms->resident_bytes = 0u;
        ms->state = MS_SHED;
        ms->fallback_active = 1u;
        ms->shed_count++;
        return 1;
    }
    return 0;
}
