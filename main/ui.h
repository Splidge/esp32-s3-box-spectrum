/* Touch gestures, header bar and settings panel. Edits cfg; no hardware access. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

extern bool ui_paused;

void ui_touch(bool down, int x, int y, int64_t now_ms);
void ui_button(bool down); /* red circle below the screen */
void ui_tick(int64_t now_ms); /* repeats a held +/- button */
void ui_draw(float fps);
