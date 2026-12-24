#include <stddef.h>
#include <stdint.h>

/*
 * Single-instance aligned storage cell for Blood2D's P3 moving-square state.
 * Contains zero game logic: Blood owns initialization, simulation, input, and layout.
 */
_Alignas(16) static uint8_t g_blood2d_state[256];

void* blood2d_state_slot(void) {
    return g_blood2d_state;
}
