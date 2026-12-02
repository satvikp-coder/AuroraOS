/*
 * tests/kernel-host/mt6765_power_test.c - Host tests for MT6765 hardware
 * helpers (mtk_uart_calc_baud, arm64_image_hdr_valid) and power_policy.
 */
#include <mt6765_hw.h>
#include <power_policy.h>
#include <stdio.h>
#include <string.h>

static int passed, failed;
#define CHECK(name, cond) do { \
    if (cond) { passed++; } \
    else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } \
} while (0)

static int unload_calls;
static void dummy_unload(void *ctx)
{
    int *flag = (int *)ctx;
    unload_calls++;
    if (flag) *flag = 1;
}

int main(void)
{
    /* --- ARM64 Image header validation --- */
    uint8_t img[64];
    memset(img, 0, sizeof img);
    CHECK("zeroed header rejected", !arm64_image_hdr_valid(img, sizeof img));
    CHECK("NULL/short header rejected", !arm64_image_hdr_valid(NULL, 64) && !arm64_image_hdr_valid(img, 32));
    img[0x38] = 'A'; img[0x39] = 'R'; img[0x3A] = 'M'; img[0x3B] = 0x64;
    CHECK("zero image_size rejected even with magic", !arm64_image_hdr_valid(img, sizeof img));
    img[0x12] = 0x10; /* 1 MiB */
    CHECK("valid ARM64 Image header accepted", arm64_image_hdr_valid(img, sizeof img));

    /* --- MTK UART baud calculation --- */
    struct mtk_uart_baud b;
    CHECK("invalid UART baud args rejected",
          mtk_uart_calc_baud(0, 115200, &b) < 0 &&
          mtk_uart_calc_baud(26000000u, 0, &b) < 0 &&
          mtk_uart_calc_baud(26000000u, 115200, NULL) < 0);
    CHECK("26 MHz @ 115200 uses standard 16x mode (HIGHS=0, div=14)",
          mtk_uart_calc_baud(26000000u, 115200u, &b) == 0 &&
          b.highspeed == 0 && b.divisor == 14u);
    CHECK("26 MHz @ 921600 uses HIGHS=3 with valid sample count",
          mtk_uart_calc_baud(26000000u, 921600u, &b) == 0 &&
          b.highspeed == 3 && b.divisor >= 1u && b.sample_count >= 3u &&
          b.sample_point == (uint8_t)((b.sample_count + 1u) / 2u));

    /* --- Power policy evaluation & model shedding --- */
    struct power_decision dec;
    struct power_telemetry tel = { 36000, 80, 0, 1 };
    power_policy_eval(&tel, &dec);
    CHECK("normal temp + 80% battery allows FULL AI",
          dec.thermal == THERMAL_NORMAL && dec.ai_mode == AI_POWER_FULL &&
          dec.max_tokens_cap == 64u && !dec.shed_model);

    tel = (struct power_telemetry){ 48000, 80, 0, 1 };
    power_policy_eval(&tel, &dec);
    CHECK("warm temp (48C) throttles AI",
          dec.thermal == THERMAL_WARM && dec.ai_mode == AI_POWER_THROTTLED && !dec.shed_model);

    tel = (struct power_telemetry){ 36000, 12, 0, 1 };
    power_policy_eval(&tel, &dec);
    CHECK("low battery (12%, discharging) throttles AI",
          dec.ai_mode == AI_POWER_THROTTLED && !dec.shed_model);

    tel = (struct power_telemetry){ 36000, 5, 1, 1 };
    power_policy_eval(&tel, &dec);
    CHECK("low battery (5%, charging) does NOT shed model",
          dec.ai_mode == AI_POWER_FULL && !dec.shed_model);

    tel = (struct power_telemetry){ 62000, 70, 1, 1 };
    power_policy_eval(&tel, &dec);
    CHECK("hot temp (62C) triggers AI_POWER_SHED",
          dec.thermal == THERMAL_HOT && dec.ai_mode == AI_POWER_SHED && dec.shed_model);

    tel = (struct power_telemetry){ 76000, 90, 1, 1 };
    power_policy_eval(&tel, &dec);
    CHECK("critical temp (76C) triggers AI_POWER_CRITICAL",
          dec.thermal == THERMAL_CRITICAL && dec.ai_mode == AI_POWER_CRITICAL && dec.shed_model);

    tel = (struct power_telemetry){ 0, 0, 0, 0 };
    power_policy_eval(&tel, &dec);
    CHECK("unavailable telemetry fails safe to THROTTLED",
          dec.ai_mode == AI_POWER_THROTTLED && !dec.shed_model);

    /* Integration with ms_tracker */
    struct ms_tracker ms;
    ms_init(&ms, 64u * 1024u * 1024u, 16u * 1024u * 1024u);
    ms.state = MS_RESIDENT;
    ms.resident_bytes = 512u * 1024u * 1024u;
    int unloaded = 0;
    tel = (struct power_telemetry){ 65000, 50, 0, 1 };
    int rc = power_policy_apply(&tel, &ms, dummy_unload, &unloaded, &dec);
    CHECK("power_policy_apply sheds resident model on HOT temp",
          rc == 1 && unloaded == 1 && unload_calls == 1 &&
          ms.state == MS_SHED && ms.resident_bytes == 0 && ms.shed_count == 1);

    printf("mt6765_power_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
