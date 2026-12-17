#pragma once

#include <stdint.h>

// Expressive mascot face moods (own renderer, no external eye library).
typedef enum {
    FACE_IDLE = 0,     // neutral / curious
    FACE_HAPPY,        // all good
    FACE_WORRIED,      // usage high or balance low
    FACE_STRESSED,     // quota exhausted / error
    FACE_DIZZY,        // request errors
    FACE_SLEEPY,       // network down / nothing to show
} face_mood_t;

// Renders one animation frame into the framebuffer and flushes it.
// t_ms drives all procedural animation; call every ~80ms.
void face_render(uint32_t t_ms, uint8_t mood);
