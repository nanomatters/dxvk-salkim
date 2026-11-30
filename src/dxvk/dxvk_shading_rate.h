#pragma once

#include <array>
#include "dxvk_include.h"

namespace dxvk {

  struct DxvkShadingRateState {
    bool enabled = false;
    std::array<std::array<VkShadingRatePaletteEntryNV, 16>, 16> palettes;

    DxvkShadingRateState() {
      for (auto& palette : palettes)
        palette.fill(VK_SHADING_RATE_PALETTE_ENTRY_1_INVOCATION_PER_PIXEL_NV);
    }
  };

}
