#include <stddef.h>
#include <stdint.h>

/*
 * Single-instance aligned storage cells for Blood2D state and named asset registry.
 * Contains zero game logic: Blood owns initialization, simulation, input, hashing, and layout.
 */
_Alignas(16) static uint8_t g_blood2d_state[16384];
_Alignas(16) static uint8_t g_blood2d_assets[16384];

void* blood2d_state_slot(void) {
    return g_blood2d_state;
}

void* blood2d_asset_slot(void) {
    return g_blood2d_assets;
}
