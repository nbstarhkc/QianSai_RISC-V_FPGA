#pragma once
#include "gba.h"
// The game's bitmap primitives are re-implemented as hardware commands; only
// SetPixel is needed by bullets.c.
void SetPixel(int X, int Y, u8 Colour);
