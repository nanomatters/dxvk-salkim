// Copyright 2026 Erhan Bilgili

#include "dxgi_hud.h"

#include <algorithm>
#include <array>
#include <d3d12.h>

#include "../dxvk/hud/dxvk_hud_font.h"
#include "../dxvk/hud/dxvk_hud_info.h"
#include "../dxvk/hud/dxvk_hud_process.h"

namespace dxvk {

  static std::string getRendererVersion(IDXGIVkSwapChain* presenter) {
    // Private ID3D12Object data shared with VKD3D: a NUL-terminated UTF-8
    // renderer name and build version, including the terminating byte.
    static const GUID rendererVersionGuid = {
      0x6af3f90b, 0x371c, 0x4260, { 0x81, 0x32, 0x47, 0x79, 0x33, 0x99, 0x02, 0x77 }
    };

    Com<ID3D12Object> device;
    std::array<char, 256> version = { };
    UINT size = version.size();

    if (SUCCEEDED(presenter->GetDevice(__uuidof(ID3D12Object),
          reinterpret_cast<void**>(&device))) && device
     && SUCCEEDED(device->GetPrivateData(rendererVersionGuid, &size, version.data()))
     && size > 1 && size <= version.size() && version[0] && !version[size - 1])
      return version.data();

    return "VKD3D";
  }


  std::unique_ptr<DxgiHud> DxgiHud::create(
          IDXGIAdapter*           adapter,
          ID3DLowLatencyDevice*   lowLatencyDevice,
          IDXGIVkSwapChain*       presenter,
    const std::string&            fallbackConfig,
          int32_t                 fpsLowsWindow) {
    if (hud::isProcessExcluded())
      return nullptr;

    std::string configString = env::getEnvVar("DXVK_HUD");

    if (configString.empty())
      configString = fallbackConfig;

    if (configString.empty())
      return nullptr;

    std::string deviceName = "D3D12 device";
    Rc<DxvkAdapter> dxvkAdapter;

    if (adapter) {
      DXGI_ADAPTER_DESC desc = { };
      Com<IDXGIDXVKAdapter> privateAdapter;

      if (SUCCEEDED(adapter->GetDesc(&desc)))
        deviceName = str::fromws(desc.Description);
      if (SUCCEEDED(adapter->QueryInterface(__uuidof(IDXGIDXVKAdapter),
            reinterpret_cast<void**>(&privateAdapter))))
        dxvkAdapter = privateAdapter->GetDXVKAdapter();
    }

    auto result = std::unique_ptr<DxgiHud>(
      new DxgiHud(std::move(configString), std::move(deviceName), dxvkAdapter,
        lowLatencyDevice, presenter, fpsLowsWindow));

    if (result->m_hudItems.empty())
      return nullptr;

    Logger::info("DXGI HUD: VKD3D renderer enabled");
    return result;
  }


  DxgiHud::DxgiHud(
          std::string             config,
          std::string             deviceName,
    const Rc<DxvkAdapter>&         adapter,
          ID3DLowLatencyDevice*   lowLatencyDevice,
          IDXGIVkSwapChain*       presenter,
          int32_t                 fpsLowsWindow)
  : m_hudItems(std::move(config), fpsLowsWindow),
    m_toggleEnabled(hud::isHudToggleEnabled()),
    m_hidden(m_hudItems.isExplicitlyEnabled("hide")) {
    if (m_hudItems.isEnabled("version"))
      m_hudItems.add<hud::HudVersionItem>("version", -1, getRendererVersion(presenter));
    m_hudItems.add<hud::HudDeviceInfoItem>("devinfo", -1,
      std::move(deviceName), std::string(), std::string());
    m_systemInfo = m_hudItems.addSystemInfoItems();
    m_presentMode = m_hudItems.add<hud::HudPresentModeItem>("present.mode", -1);
    m_hudItems.addCpuTelemetryItems(adapter);
    m_hudItems.addGpuTelemetryItems(adapter);
    m_hudItems.addFpsItems();
    m_hudItems.add<hud::HudFpsLowItem>("fps_lows", -1,
      m_hudItems.fpsLowsWindowNs());
    m_hudItems.add<hud::HudClientApiItem>("api", 1, "D3D12");
    m_hudItems.addReflexItems(lowLatencyDevice);

    if (m_hudItems.presentTelemetryEnabled()) {
      Com<IDXGIVkSwapChainPresentTelemetry> presentTelemetry;
      presenter->QueryInterface(__uuidof(IDXGIVkSwapChainPresentTelemetry),
        reinterpret_cast<void**>(&presentTelemetry));
      m_hudItems.addPresentTelemetryItems(presentTelemetry.ptr());
    }

    m_vertices.reserve(MaxVertices);
  }


  void DxgiHud::render(
          IDXGIVkSwapChainHud*     presenter,
          uint32_t                 surfaceWidth,
          uint32_t                 surfaceHeight,
          DXGI_COLOR_SPACE_TYPE    colorSpace) {
    if (m_failed)
      return;

    if (m_presentMode)
      m_presentMode->setPresentMode(VkPresentModeKHR(presenter->GetPresentMode()));

    auto now = dxvk::high_resolution_clock::now();

    if ((m_systemInfo || m_toggleEnabled) && now >= m_nextPresentationUpdate) {
      uint32_t feedback = hud::queryWineDisplayFeedback();
      m_hidden = m_hudItems.isExplicitlyEnabled("hide")
        != (m_toggleEnabled && (feedback & hud::WineDisplayFeedbackHudVisibility));
      hud::HudPresentationColorSpace hudColorSpace = hud::HudPresentationColorSpace::Sdr;
      if (colorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
        hudColorSpace = hud::HudPresentationColorSpace::Hdr10;
      else if (colorSpace == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709)
        hudColorSpace = hud::HudPresentationColorSpace::ScRgb;

      bool directScanout = feedback & hud::WineDisplayFeedbackDirectScanout;
      bool variableRefresh = feedback & hud::WineDisplayFeedbackVariableRate;
      if (m_systemInfo)
        m_systemInfo->setPresentationStatus(hudColorSpace, directScanout, variableRefresh);
      m_nextPresentationUpdate = now + std::chrono::seconds(1);
    }

    m_hudItems.update();
    m_vertices.clear();
    // Submit an empty vertex list while hidden so VKD3D drops the previous HUD.
    if (!m_hidden)
      m_hudItems.render(*this, surfaceWidth, surfaceHeight);

    const auto& font = hud::g_hudFont;
    DXGI_VK_HUD_DATA data = { };
    data.StructSize = sizeof(data);
    data.VertexCount = uint32_t(m_vertices.size());
    data.pVertices = m_vertices.data();
    data.Scale = m_hudItems.options().scale;
    data.Opacity = m_hudItems.options().opacity;
    data.FontWidth = font.width;
    data.FontHeight = font.height;
    data.FontDataSize = font.width * font.height;
    data.pFontData = font.texture;

    HRESULT hr = presenter->SetHudData(&data);

    // Older vkd3d HUD interfaces reject larger batches. Keep the HUD working
    // within their original limit instead of disabling it after the first graph.
    if (hr == E_INVALIDARG && data.VertexCount > LegacyMaxVertices) {
      m_vertexLimit = LegacyMaxVertices;
      data.VertexCount = uint32_t(m_vertexLimit / 6 * 6);
      hr = presenter->SetHudData(&data);
      if (SUCCEEDED(hr))
        Logger::warn("DXGI HUD: Older presenter limits HUD to 8192 vertices. Large layouts may be truncated");
    }

    if (FAILED(hr)) {
      Logger::warn(str::format("DXGI HUD: IDXGIVkSwapChainHud::SetHudData failed with error ", hr));
      m_failed = true;
    }
  }


  void DxgiHud::drawRect(hud::HudPos position, hud::HudPos size, uint32_t color) {
    if (size.x <= 0 || size.y <= 0 || !(color >> 24) || m_vertices.size() + 6 > m_vertexLimit)
      return;

    const auto& font = hud::g_hudFont;
    float x0 = float(position.x), y0 = float(position.y);
    float x1 = x0 + float(size.x), y1 = y0 + float(size.y);
    float u0 = float(font.width) - 3.5f, v0 = float(font.height) - 3.5f;
    float u1 = float(font.width) - 0.5f, v1 = float(font.height) - 0.5f;

    // The existing D3D12 HUD renderer sees an ordinary textured quad.
    const std::array<DXGI_VK_HUD_VERTEX, 6> quad = {{
      { { x0, y0 }, { u0, v0 }, color, 0 },
      { { x1, y0 }, { u1, v0 }, color, 0 },
      { { x0, y1 }, { u0, v1 }, color, 0 },
      { { x0, y1 }, { u0, v1 }, color, 0 },
      { { x1, y0 }, { u1, v0 }, color, 0 },
      { { x1, y1 }, { u1, v1 }, color, 0 },
    }};
    m_vertices.insert(m_vertices.end(), quad.begin(), quad.end());
  }


  void DxgiHud::drawText(
          uint32_t                size,
          hud::HudPos             position,
          uint32_t                color,
          std::string_view        text) {
    if (text.empty() || m_vertices.size() + 6 > m_vertexLimit)
      return;

    const auto& font = hud::g_hudFont;
    float sizeFactor = float(size) / float(font.size);

    for (size_t i = 0; i < text.size() && m_vertices.size() + 6 <= m_vertexLimit; i++) {
      uint32_t codePoint = uint8_t(text[i]);
      const hud::HudGlyph* glyph = nullptr;

      for (uint32_t j = 0; j < font.charCount; j++) {
        if (font.glyphs[j].codePoint == codePoint) {
          glyph = &font.glyphs[j];
          break;
        }
      }

      if (!glyph) {
        for (uint32_t j = 0; j < font.charCount; j++) {
          if (font.glyphs[j].codePoint == '?') {
            glyph = &font.glyphs[j];
            break;
          }
        }
      }

      if (!glyph)
        continue;

      float x0 = float(position.x) + sizeFactor
        * (float(font.advance * i) - float(glyph->originX));
      float y0 = float(position.y) - sizeFactor * float(glyph->originY);
      float x1 = x0 + sizeFactor * float(glyph->w);
      float y1 = y0 + sizeFactor * float(glyph->h);
      float u0 = float(glyph->x);
      float v0 = float(glyph->y);
      float u1 = float(glyph->x + glyph->w);
      float v1 = float(glyph->y + glyph->h);

      const std::array<DXGI_VK_HUD_VERTEX, 6> quad = {{
        { { x0, y0 }, { u0, v0 }, color, 0 },
        { { x1, y0 }, { u1, v0 }, color, 0 },
        { { x0, y1 }, { u0, v1 }, color, 0 },
        { { x0, y1 }, { u0, v1 }, color, 0 },
        { { x1, y0 }, { u1, v0 }, color, 0 },
        { { x1, y1 }, { u1, v1 }, color, 0 },
      }};

      m_vertices.insert(m_vertices.end(), quad.begin(), quad.end());
    }
  }

}
