#include "dxvk_hud.h"
#include "dxvk_hud_info.h"
#include "dxvk_hud_process.h"
#include "../dxvk_presenter.h"

namespace dxvk::hud {
  
  Hud::Hud(
    const Rc<DxvkDevice>&     device,
          ID3DLowLatencyDevice* lowLatencyDevice,
    const Rc<Presenter>&      presenter)
  : m_device        (device),
    m_hasDxgiColorSpace(presenter != nullptr),
    m_renderer      (device),
    m_hudItems      (device),
    m_toggleEnabled(isHudToggleEnabled()),
    m_hidden(m_hudItems.isExplicitlyEnabled("hide")) {
    addItem<HudVersionItem>("version", -1);
    addItem<HudDeviceInfoItem>("devinfo", -1, m_device);
    m_systemInfo = m_hudItems.addSystemInfoItems();
    m_presentMode = addItem<HudPresentModeItem>("present.mode", -1);
    if (m_presentMode)
      m_presenter = presenter;
    m_hudItems.addCpuTelemetryItems(device->adapter());
    m_hudItems.addGpuTelemetryItems(device->adapter());
    m_hudItems.addFpsItems();
    m_latencyItem = addItem<HudLatencyItem>("latency", -1);
    addItem<HudFpsLowItem>("fps_lows", -1, m_hudItems.fpsLowsWindowNs());
    addItem<HudFrameTimeItem>("frametimes", -1, device, &m_renderer);
    addItem<HudSubmissionStatsItem>("submissions", -1, device);
    addItem<HudDrawCallStatsItem>("drawcalls", -1, device);
    addItem<HudPipelineStatsItem>("pipelines", -1, device);
    addItem<HudDescriptorStatsItem>("descriptors", -1, device);
    addItem<HudMemoryStatsItem>("memory", -1, device);
    addItem<HudMemoryDetailsItem>("allocations", -1, device, &m_renderer);
    addItem<HudCsThreadItem>("cs", -1, device);
    if (!m_hudItems.isEnabled("gpu") || m_hudItems.isExplicitlyEnabled("gpuload"))
      addItem<HudGpuLoadItem>("gpuload", -1, device);
    addItem<HudCompilerActivityItem>("compiler", -1, device);
    m_hudItems.addReflexItems(lowLatencyDevice);
    m_presentTelemetry = m_hudItems.addPresentTelemetryItems(presenter);
  }


  Hud::~Hud() {
    
  }


  void Hud::setPresenter(const Rc<Presenter>& presenter) {
    if (m_presentMode)
      m_presenter = presenter;
    if (m_presentTelemetry)
      m_presentTelemetry->setPresenter(presenter);
  }


  void Hud::update(Presenter& presenter, VkColorSpaceKHR colorSpace) {
    if (m_presentMode)
      m_presentMode->setPresentMode(m_presenter != nullptr
        ? m_presenter->getPresentMode() : VK_PRESENT_MODE_MAX_ENUM_KHR);

    auto now = dxvk::high_resolution_clock::now();

    // Visibility must keep updating when hidden, including without a winsys item.
    if (!empty() && (m_systemInfo || m_toggleEnabled) && now >= m_nextPresentationUpdate) {
      uint32_t feedback = queryWineDisplayFeedback();
      m_hidden = m_hudItems.isExplicitlyEnabled("hide")
        != (m_toggleEnabled && (feedback & WineDisplayFeedbackHudVisibility));
      bool directScanout = feedback & WineDisplayFeedbackDirectScanout;
      bool variableRefresh = feedback & WineDisplayFeedbackVariableRate;

      HudPresentationColorSpace hudColorSpace = HudPresentationColorSpace::Sdr;
      if (m_hasDxgiColorSpace) {
        if (colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT)
          hudColorSpace = HudPresentationColorSpace::Hdr10;
        else if (colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT)
          hudColorSpace = HudPresentationColorSpace::ScRgb;
      }

      if (m_systemInfo)
        m_systemInfo->setPresentationStatus(hudColorSpace, directScanout, variableRefresh);
      m_nextPresentationUpdate = now + std::chrono::seconds(1);
    }

    m_hudItems.update(&presenter);

    if (m_latencyItem)
      m_latencyItem->update(presenter, now);
  }


  void Hud::render(
    const Rc<DxvkCommandList>&ctx,
    const Rc<DxvkImageView>&  dstView) {
    if (!visible())
      return;

    auto key = m_renderer.getPipelineKey(dstView);
    const auto& options = m_hudItems.options();
    VkExtent3D surfaceSize = dstView->mipLevelExtent(0u);

    m_renderer.beginFrame(ctx, dstView, options);
    m_hudItems.render(ctx, key, options, m_renderer,
      surfaceSize.width, surfaceSize.height);
    m_renderer.flushDraws(ctx, dstView, options);
    m_renderer.endFrame(ctx);
  }


  Rc<Hud> Hud::createHud(
    const Rc<DxvkDevice>&     device,
          ID3DLowLatencyDevice* lowLatencyDevice,
    const Rc<Presenter>&      presenter) {
    if (isProcessExcluded())
      return nullptr;

    return new Hud(device, lowLatencyDevice, presenter);
  }
  
}
