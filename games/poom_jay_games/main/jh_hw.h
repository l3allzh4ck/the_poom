/*
 * SPDX-License-Identifier: MIT
 *
 * The POOM side of the Arduboy adapter: screen, buttons, buzzer, clock,
 * saves and the way back to the POOM menu. jh_hw.c implements it for the
 * POOM (ESP-IDF); the adapter in core/ only talks to the hardware through
 * these functions.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JH_SCREEN_BYTES (1024U) /* 128 x 64, Arduboy page layout */
#define JH_EEPROM_BYTES (1024U) /* same size as the Arduboy EEPROM */

/* Start everything the game needs. Called once before the game's setup(). */
void jh_init(void);

/* Send a finished frame (Arduboy page layout) to the screen. */
void jh_display(const uint8_t *frame);
void jh_invert(bool inverted);

/* Buttons held right now, as Arduboy button bits. Also watches the exit
 * combo and goes back to the POOM menu when it is held. */
uint8_t jh_buttons(void);

uint32_t jh_millis(void);
uint32_t jh_micros(void);
void jh_delay_ms(uint32_t ms);
/* Give the rest of the system a moment (at least one tick). */
void jh_idle(void);
uint32_t jh_random_seed(void);

/* Short critical section shared by the game and the sound tick. */
void jh_lock(void);
void jh_unlock(void);

/* Buzzer: frequency in Hz, 0 = silent. Only the sound tick calls this. */
void jh_buzzer(uint16_t hz);

/* The game's saves. load() fills buf (0xFF where nothing was saved yet) and
 * save() keeps it. Each game has its own NVS namespace. */
void jh_eeprom_load(uint8_t *buf, size_t len);
void jh_eeprom_save(const uint8_t *buf, size_t len);
/* FX save block: returns the number of bytes read (0 = nothing saved). */
size_t jh_fxsave_load(uint8_t *buf, size_t len);
void jh_fxsave_save(const uint8_t *buf, size_t len);

/* The adapter calls these (implemented in core/). */
void jay_sound_tick_1ms(void); /* called every millisecond */
void jay_before_exit(void);    /* last chance to keep unsaved data */

#ifdef __cplusplus
}
#endif
