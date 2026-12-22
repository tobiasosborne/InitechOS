/* What the desktop must know of the keyboard and mouse after a DOS program
 * has had them. The program owns every key and movement, so none is queued
 * for the desktop: a long session filled the 256-event raw ring, and a full
 * ring drops the newest event, the release of Shift among them (initech-2c6mm
 * with typing, initech-ut5oi with mouse motion). Only the last state of each
 * modifier key, Caps Lock's presses and the mouse buttons are kept, and
 * replayed as set 1 bytes when the desktop resumes. */
#ifndef FLAIR_DOS_INPUT_H
#define FLAIR_DOS_INPUT_H
#include <stdint.h>

typedef struct {
    uint8_t ext, skip;       /* after an E0 prefix; bytes left of an E1 key */
    uint8_t last[2][5];      /* last byte of each modifier, plain and E0    */
    uint8_t caps_down;       /* Caps Lock held: its repeats do not count    */
    uint8_t caps_presses;    /* parity                                      */
    uint8_t buttons_seen, buttons;
} dos_input_t;

#define DOS_INPUT_REPLAY_MAX 20u
void dos_input_begin(dos_input_t *s, int caps_down);
void dos_input_key(dos_input_t *s, uint8_t byte);
void dos_input_mouse(dos_input_t *s, uint8_t buttons);
/* Fills bytes[DOS_INPUT_REPLAY_MAX] and returns how many. */
unsigned dos_input_replay(const dos_input_t *s, uint8_t *bytes);
#endif
