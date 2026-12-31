# Blood2D Cookbook

Practical copy-paste recipes for **Blood `0.0.28`** and **C ABI v12**. See [api-reference.md](api-reference.md) for the full module list and CLI flags.

---

## 1. Responsive Viewport, Safe Area & Camera Shake

```blood
let vp = blood2d.math.Viewport.new(w, h, 540.0, 960.0, .Contain).with_safe_insets(s.safe)
let safe = vp.safe_rect()
let hud_pos = vp.virtual_to_screen(safe.x + 16.0, safe.y + 16.0)

// Camera with smooth follow and deterministic screen shake (zero heap allocation).
s.camera.x = blood2d.math.lerp_f32(s.camera.x, s.px, blood2d.math.min_f32(1.0, dt * 8.0))
s.camera.y = blood2d.math.lerp_f32(s.camera.y, s.py, blood2d.math.min_f32(1.0, dt * 8.0))
s.camera.shake(9.0, 0.20)
s.camera.step_shake(dt, s.tick_count)
let sprite_rect = s.camera.world_rect_to_screen(vp, blood2d.math.Rect.new(s.px - 24.0, s.py - 24.0, 48.0, 48.0))
```

---

## 2. Floating Analog `VirtualStick` + Action Button

```blood
// In GameState:
//   pub stick: blood2d.input.VirtualStick = blood2d.input.VirtualStick.floating(46.0, 0.08)

let v = s.viewport.screen_to_virtual(sx, sy)
if blood2d.graphics.button_pressed(dash_btn(safe), action, v.x, v.y) {
    // Trigger dash immediately without stealing the thumbstick pointer.
    return
}
let _ = s.stick.apply(action, pointer_id, v.x, v.y)

// In sim_update:
let dir = s.stick.vector()
let vx = dir.x * move_speed * dt
let vy = dir.y * move_speed * dt
```

---

## 3. Scissor-Clipped `ScrollView` Menu

```blood
// Create once when entering the menu (or keep in GameState):
let list_rect = blood2d.math.Rect.new(36.0, 204.0, 468.0, 562.0)
let sv = blood2d.graphics.ScrollView.new(list_rect, item_count.to_f32() * 96.0 - 12.0)

// Touch handling (drag scrolls, clean tap selects item):
if sv.apply_touch(action, pointer_id, v.x, v.y) {
    let idx = sv.consume_tap_item(96.0, 84.0, item_count)
    if idx >= 0 { select_floor((idx + 1).to_u32()) }
}

// Rendering inside hardware scissor clip (with culling to stay under MAX_DRAW_CMDS = 2048):
n = blood2d.graphics.push_cmd(mut out, n, blood2d.graphics.clip_push_cmd(vp.to_screen_rect(list_rect)))
for i in 0..item_count {
    let content_y = i.to_f32() * 96.0
    if !sv.is_visible(content_y, 84.0) { continue }
    let cy = sv.item_screen_y(content_y)
    // draw card at (list_rect.x, cy, list_rect.w, 84.0)
}
n = blood2d.graphics.push_cmd(mut out, n, blood2d.graphics.clip_reset_cmd())
n = sv.scrollbar_cmds(vp, mut out, n, list_rect.right() - 2.0, 4.0, 4.0, divider, accent)
```

---

## 4. Top-Down Tile Navigation (`blood2d.tile`)

```blood
// Move player with axis-separated sliding + doorway corner-slip:
let next = blood2d.tile.move_with_slide(s.map[..], s.map_w, s.map_h, TILE_SZ, s.px, s.py, dx, dy, 8.0, T_WALL)
s.px = next.x; s.py = next.y

// Exact swept-AABB bullet path (matches projectile wall collision so shots never loop into corners):
if blood2d.tile.has_bullet_path(s.map[..], s.map_w, s.map_h, TILE_SZ, ex, ey, s.px, target_y, 4.0, T_WALL) {
    fire_at(s.px, target_y)
}

// Shortest-path AI around walls (compute once per frame, O(map_w * map_h), max 529 cells):
let dist: [i16; 529] = [-1; 529]
blood2d.tile.fill_bfs_dist(s.map[..], s.map_w, s.map_h, (s.px / TILE_SZ).to_i32(), (s.py / TILE_SZ).to_i32(), T_WALL, mut dist[..])
let step = blood2d.tile.bfs_next_dir(s.map_w, s.map_h, TILE_SZ, dist[..], ex, ey, 12)
```

---

## 5. Unbiased Shuffled Choices (`Rng.shuffle_u8`)

Never generate 3 distinct options with small modular offsets like `(a + 1 + rng % 3) % 7` — pinning `a` can starve specific items permanently. Shuffle the pool instead:

```blood
let pool: [u8; 7] = [0u8, 1u8, 2u8, 3u8, 4u8, 5u8, 6u8]
s.rng.shuffle_u8(mut pool[..])
let choice0 = pool[0]
let choice1 = pool[1]
let choice2 = pool[2]
```

---

## 6. Binary Save Persistence (`SaveStore` + `filesDir`)

```blood
// On score/unlock update:
let _ = s.save.set_i32("unlocked_floor", s.unlocked_floor.to_i32())
let _ = s.save.set_i32("best_f1", s.best_f1.to_i32())

// Exported hooks called automatically by Android host (filesDir/blood2d_save.bin):
@export("game_save_load")
pub fn save_load(data: [u8]) -> i32 { ... s.save.decode_bytes(data, SAVE_VERSION) ... }

@export("game_save_export")
pub fn save_export(mut out: [u8]) -> u32 { ... s.save.encode_bytes(mut out) ... }
```

---

## 7. Looping Background Music & SFX (`AudioState`)

```blood
s.audio.set_music_volume(0.50)
s.audio.set_sfx_volume(0.95)
s.audio.play_music(5u32, true)   // matches info.json assets.audio_slots["music/theme.wav"] = 5
s.audio.play_sfx(blood2d.audio.SFX_SCORE)

// In game_snapshot(): drain audio state into FrameSnapshot once per frame.
```

---

## 8. Custom Fragment Shader Hook (`info.json` + `custom_cmd`)

In `info.json`:
```json
{
  "custom_shader": {
    "frag": "shaders/pulse.frag",
    "gles3_frag": "shaders/pulse.gles3.frag"
  }
}
```

Draw with material slot `0..3` (`CMD_CUSTOM_BASE + slot`):
```blood
let cmd = blood2d.graphics.custom_cmd(0u32, entry.slot, rect, uv, blood2d.math.Color.white(), 0.0, 0u32)
n = blood2d.graphics.push_cmd(mut out, n, cmd)
```

---

## 9. Standalone External Game (`blood2d new` / `blood2d sync`)

```sh
blood2d new ../my-game --name "My Game" --renderer vulkan
blood2d build ../my-game --renderer vulkan
blood2d build ../my-game --release --aab     # Ready for Play Store (set BLOOD2D_KEYSTORE* env vars to sign)
blood2d sync ../my-game                      # Refresh vendored vendor/blood2d/ after SDK updates
```
