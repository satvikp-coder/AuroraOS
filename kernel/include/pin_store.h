#ifndef AURORA_PIN_STORE_H
#define AURORA_PIN_STORE_H

#include <pin_lock.h>

#define PIN_STORE_NAME "pin.v1"
enum pin_store_status { PIN_STORE_OK, PIN_STORE_ABSENT, PIN_STORE_INVALID, PIN_STORE_IO };

/* Read the private shell-owned record from AuroraFS. Only PIN_STORE_OK changes pin. */
int pin_store_load(struct pin_lock *pin, uint64_t now_ms);
/* Update only a retry count on an existing credential. True only after exact readback. */
int pin_store_save_retry(const struct pin_lock *prior, const struct pin_lock *next);

#endif
