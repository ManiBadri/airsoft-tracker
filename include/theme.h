#pragma once

#include <stdint.h>

struct ThemeColors {
  uint16_t backgroundColor;
  uint16_t textColor;
};

constexpr ThemeColors DARK_THEME = {0x0000, 0xFFFF};
constexpr ThemeColors LIGHT_THEME = {0xFFFF, 0x0000};
