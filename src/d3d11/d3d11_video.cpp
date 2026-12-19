#include <algorithm>

#include "d3d11_context_imm.h"
#include "d3d11_video.h"

#include <d3d11_video_blit_frag.h>
#include <d3d11_video_blit_vert.h>

#include "../dxvk/dxvk_shader_spirv.h"

namespace dxvk {

  D3D11VideoProcessorEnumerator::D3D11VideoProcessorEnumerator(
          D3D11Device*            pDevice,
    const D3D11_VIDEO_PROCESSOR_CONTENT_DESC& Desc)
  : D3D11DeviceChild<ID3D11VideoProcessorEnumerator1>(pDevice),
    m_desc(Desc), m_destructionNotifier(this) {

  }


  D3D11VideoProcessorEnumerator::~D3D11VideoProcessorEnumerator() {

  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorEnumerator::QueryInterface(
          REFIID                  riid,
          void**                  ppvObject) {
    if (riid == __uuidof(IUnknown)
     || riid == __uuidof(ID3D11DeviceChild)
     || riid == __uuidof(ID3D11VideoProcessorEnumerator)
     || riid == __uuidof(ID3D11VideoProcessorEnumerator1)) {
      *ppvObject = ref(this);
      return S_OK;
    }

    if (riid == __uuidof(ID3DDestructionNotifier)) {
      *ppvObject = ref(&m_destructionNotifier);
      return S_OK;
    }

    if (logQueryInterfaceError(__uuidof(ID3D11VideoProcessorEnumerator), riid)) {
      Logger::warn("D3D11VideoProcessorEnumerator::QueryInterface: Unknown interface query");
      Logger::warn(str::format(riid));
    }

    return E_NOINTERFACE;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorEnumerator::GetVideoProcessorContentDesc(
          D3D11_VIDEO_PROCESSOR_CONTENT_DESC* pContentDesc) {
    *pContentDesc = m_desc;
    return S_OK;
  }


  enum class VideoFormat { Unsupported, Rgb, Planar, Ayuv };


  static VideoFormat GetVideoFormat(DXGI_FORMAT format) {
    switch (format) {
      case DXGI_FORMAT_NV12:
      case DXGI_FORMAT_420_OPAQUE:
      case DXGI_FORMAT_P010:
      case DXGI_FORMAT_P016:
        return VideoFormat::Planar;

      case DXGI_FORMAT_AYUV:
        return VideoFormat::Ayuv;

      case DXGI_FORMAT_R8G8B8A8_UNORM:
      case DXGI_FORMAT_B8G8R8A8_UNORM:
      case DXGI_FORMAT_B8G8R8X8_UNORM:
      case DXGI_FORMAT_R10G10B10A2_UNORM:
      case DXGI_FORMAT_R16G16B16A16_UNORM:
      case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return VideoFormat::Rgb;

      default:
        return VideoFormat::Unsupported;
    }
  }


  struct VideoColorSpace {
    DXGI_COLOR_SPACE_TYPE space;
    DXGI_COLOR_SPACE_TYPE rgb;
    bool studio;
    float kr, kb;

    bool isYCbCr() const { return kr != 0.0f; }
  };


  static VideoColorSpace DecodeColorSpace(DXGI_COLOR_SPACE_TYPE space) {
    constexpr auto bt709 = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    constexpr auto bt2020 = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020;
    constexpr auto pq = DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;

    switch (space) {
      case DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709:          return { space, bt709,  true,  0, 0 };
      case DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P2020:         return { space, bt2020, true,  0, 0 };
      case DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020:       return { space, pq,     true,  0, 0 };
      case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
      case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020:
      case DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:
      case DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709:            return { space, space,  false, 0, 0 };
      case DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601:        return { space, bt709,  true,  0.2990f, 0.1140f };
      case DXGI_COLOR_SPACE_YCBCR_FULL_G22_NONE_P709_X601:
      case DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601:          return { space, bt709,  false, 0.2990f, 0.1140f };
      case DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709:        return { space, bt709,  true,  0.2126f, 0.0722f };
      case DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709:          return { space, bt709,  false, 0.2126f, 0.0722f };
      case DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020:       return { space, bt2020, true,  0.2627f, 0.0593f };
      case DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020:         return { space, bt2020, false, 0.2627f, 0.0593f };
      case DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020:     return { space, pq,     true,  0.2627f, 0.0593f };
      // No exact RGB match for these chroma locations or HLG. Keep the
      // original space for passthrough and use the BT.2020 matrix for RGB.
      case DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_TOPLEFT_P2020:
      case DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020:
      case DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020:   return { space, space,  true,  0.2627f, 0.0593f };
      case DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020:     return { space, space,  false, 0.2627f, 0.0593f };
      default:                                                 return { space, DXGI_COLOR_SPACE_CUSTOM, false, 0, 0 };
    }
  }


  enum class VideoConversion { Unsupported, Matrix, Approximate };


  static VideoConversion GetVideoConversion(
          DXGI_FORMAT           srcFormat,
          DXGI_FORMAT           dstFormat,
    const VideoColorSpace&      src,
    const VideoColorSpace&      dst) {
    auto input = GetVideoFormat(srcFormat);
    auto output = GetVideoFormat(dstFormat);
    if (input == VideoFormat::Unsupported || output == VideoFormat::Unsupported
     || src.rgb == DXGI_COLOR_SPACE_CUSTOM || dst.rgb == DXGI_COLOR_SPACE_CUSTOM
     || src.isYCbCr() != (input != VideoFormat::Rgb) || dst.isYCbCr() != (output != VideoFormat::Rgb))
      return VideoConversion::Unsupported;

    // Planar output only supports passing the original planes through.
    if (output != VideoFormat::Rgb
     && (output != VideoFormat::Planar || srcFormat != dstFormat || src.space != dst.space))
      return VideoConversion::Unsupported;

    return src.rgb == dst.rgb ? VideoConversion::Matrix : VideoConversion::Approximate;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorEnumerator::CheckVideoProcessorFormat(
          DXGI_FORMAT             Format,
          UINT*                   pFlags) {
    if (!pFlags)
      return E_INVALIDARG;

    *pFlags = 0;
    auto format = GetVideoFormat(Format);
    UINT caps = 0;
    if (format == VideoFormat::Unsupported || FAILED(m_parent->CheckFormatSupport(Format, &caps))
     || !(caps & D3D11_FORMAT_SUPPORT_TEXTURE2D))
      return S_OK;

    if (caps & D3D11_FORMAT_SUPPORT_VIDEO_PROCESSOR_INPUT)
      *pFlags |= D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT;

    // AYUV requires a swizzled input view which cannot be a render target.
    if (format != VideoFormat::Ayuv && (caps & D3D11_FORMAT_SUPPORT_VIDEO_PROCESSOR_OUTPUT))
      *pFlags |= D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT;

    return S_OK;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorEnumerator::CheckVideoProcessorFormatConversion(
          DXGI_FORMAT             InputFormat,
          DXGI_COLOR_SPACE_TYPE   InputColorSpace,
          DXGI_FORMAT             OutputFormat,
          DXGI_COLOR_SPACE_TYPE   OutputColorSpace,
          BOOL*                   pSupported) {
    if (!pSupported)
      return E_INVALIDARG;

    UINT input, output;
    CheckVideoProcessorFormat(InputFormat, &input);
    CheckVideoProcessorFormat(OutputFormat, &output);

    *pSupported = (input & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT)
               && (output & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)
               && GetVideoConversion(InputFormat, OutputFormat, DecodeColorSpace(InputColorSpace),
                      DecodeColorSpace(OutputColorSpace)) == VideoConversion::Matrix;
    return S_OK;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorEnumerator::GetVideoProcessorCaps(
          D3D11_VIDEO_PROCESSOR_CAPS* pCaps) {
    static bool s_errorShown = false;

    if (!std::exchange(s_errorShown, true))
      Logger::warn("D3D11VideoProcessorEnumerator::GetVideoProcessorCaps: semi-stub");

    if (!pCaps)
      return E_INVALIDARG;

    *pCaps = {};
    pCaps->FeatureCaps = D3D11_VIDEO_PROCESSOR_FEATURE_CAPS_MIRROR
                       | D3D11_VIDEO_PROCESSOR_FEATURE_CAPS_SHADER_USAGE;
    pCaps->RateConversionCapsCount = 1;
    pCaps->MaxInputStreams = D3D11_VK_VIDEO_STREAM_COUNT;
    pCaps->MaxStreamStates = D3D11_VK_VIDEO_STREAM_COUNT;
    return S_OK;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorEnumerator::GetVideoProcessorRateConversionCaps(
          UINT                    TypeIndex,
          D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS* pCaps) {
    static bool s_errorShown = false;

    if (!std::exchange(s_errorShown, true))
      Logger::warn("D3D11VideoProcessorEnumerator::GetVideoProcessorRateConversionCaps: semi-stub");

    if (!pCaps || TypeIndex)
      return E_INVALIDARG;

    *pCaps = {};
    if (m_desc.InputFrameFormat == D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE) {
      pCaps->ProcessorCaps = D3D11_VIDEO_PROCESSOR_PROCESSOR_CAPS_FRAME_RATE_CONVERSION;
    } else {
      pCaps->ProcessorCaps = D3D11_VIDEO_PROCESSOR_PROCESSOR_CAPS_DEINTERLACE_BOB;
      pCaps->PastFrames = 1;
      pCaps->FutureFrames = 1;
    }
    return S_OK;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorEnumerator::GetVideoProcessorCustomRate(
          UINT                    TypeIndex,
          UINT                    CustomRateIndex,
          D3D11_VIDEO_PROCESSOR_CUSTOM_RATE* pRate) {
    static bool s_errorShown = false;

    if (!std::exchange(s_errorShown, true))
      Logger::warn("D3D11VideoProcessorEnumerator::GetVideoProcessorCustomRate: Stub");

    return E_NOTIMPL;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorEnumerator::GetVideoProcessorFilterRange(
          D3D11_VIDEO_PROCESSOR_FILTER        Filter,
          D3D11_VIDEO_PROCESSOR_FILTER_RANGE* pRange) {
    static bool s_errorShown = false;

    if (!std::exchange(s_errorShown, true))
      Logger::warn("D3D11VideoProcessorEnumerator::GetVideoProcessorFilterRange: Stub");

    return E_NOTIMPL;
  }




  D3D11VideoProcessor::D3D11VideoProcessor(
          D3D11Device*                    pDevice,
          D3D11VideoProcessorEnumerator*  pEnumerator,
          UINT                            RateConversionIndex)
  : D3D11DeviceChild<ID3D11VideoProcessor>(pDevice),
    m_enumerator(pEnumerator), m_rateConversionIndex(RateConversionIndex),
    m_destructionNotifier(this) {

  }


  D3D11VideoProcessor::~D3D11VideoProcessor() {

  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessor::QueryInterface(
          REFIID                  riid,
          void**                  ppvObject) {
    if (riid == __uuidof(IUnknown)
     || riid == __uuidof(ID3D11DeviceChild)
     || riid == __uuidof(ID3D11VideoProcessor)) {
      *ppvObject = ref(this);
      return S_OK;
    }

    if (riid == __uuidof(ID3DDestructionNotifier)) {
      *ppvObject = ref(&m_destructionNotifier);
      return S_OK;
    }

    if (logQueryInterfaceError(__uuidof(ID3D11VideoProcessor), riid)) {
      Logger::warn("D3D11VideoProcessor::QueryInterface: Unknown interface query");
      Logger::warn(str::format(riid));
    }

    return E_NOINTERFACE;
  }


  void STDMETHODCALLTYPE D3D11VideoProcessor::GetContentDesc(
          D3D11_VIDEO_PROCESSOR_CONTENT_DESC *pDesc) {
    m_enumerator->GetVideoProcessorContentDesc(pDesc);
  }


  void STDMETHODCALLTYPE D3D11VideoProcessor::GetRateConversionCaps(
          D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS *pCaps) {
    m_enumerator->GetVideoProcessorRateConversionCaps(m_rateConversionIndex, pCaps);
  }




  D3D11VideoProcessorView::D3D11VideoProcessorView(
          D3D11Device*            pDevice,
          ID3D11Resource*         pResource,
          DxvkImageViewKey        viewInfo)
  : m_resource(pResource), m_image(GetCommonTexture(pResource)->GetImage()) {
    D3D11_COMMON_RESOURCE_DESC resourceDesc = { };
    GetCommonResourceDesc(pResource, &resourceDesc);

    DXGI_VK_FORMAT_INFO formatInfo = pDevice->LookupFormat(resourceDesc.Format, DXGI_VK_FORMAT_MODE_COLOR);
    DXGI_VK_FORMAT_FAMILY formatFamily = pDevice->LookupFamily(resourceDesc.Format, DXGI_VK_FORMAT_MODE_COLOR);

    VkImageAspectFlags aspectMask = lookupFormatInfo(formatInfo.Format)->aspectMask;

    viewInfo.format = formatInfo.Format;
    viewInfo.packedSwizzle = DxvkImageViewKey::packSwizzle(formatInfo.Swizzle);
    viewInfo.aspects = aspectMask;

    m_layers.aspectMask = aspectMask;
    m_layers.baseArrayLayer = viewInfo.layerIndex;
    m_layers.layerCount = viewInfo.layerCount;
    m_layers.mipLevel = viewInfo.mipIndex;

    // Create shadow image if we know that the base image is incompatible
    // with the required usage flags and cannot be relocated.
    if (m_image->info().shared && (m_image->info().usage & viewInfo.usage) != viewInfo.usage) {
      DxvkImageCreateInfo imageInfo = { };
      imageInfo.type = m_image->info().type;
      imageInfo.format = viewInfo.format;
      imageInfo.sampleCount = m_image->info().sampleCount;
      imageInfo.extent = m_image->mipLevelExtent(viewInfo.mipIndex);
      imageInfo.numLayers = viewInfo.layerCount;
      imageInfo.mipLevels = viewInfo.mipCount;
      imageInfo.usage = viewInfo.usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
      imageInfo.stages = VK_PIPELINE_STAGE_TRANSFER_BIT;
      imageInfo.access = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
      imageInfo.layout = VK_IMAGE_LAYOUT_GENERAL;
      imageInfo.debugName = "Video shadow image";

      if (viewInfo.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) {
        imageInfo.stages |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        imageInfo.access |= VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
        imageInfo.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      }

      if (viewInfo.usage & VK_IMAGE_USAGE_SAMPLED_BIT) {
        imageInfo.stages |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        imageInfo.access |= VK_ACCESS_SHADER_READ_BIT;

        if (imageInfo.layout != VK_IMAGE_LAYOUT_GENERAL)
          imageInfo.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      }

      if (viewInfo.aspects != VK_IMAGE_ASPECT_COLOR_BIT) {
        imageInfo.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT
                        |  VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
      }

      m_shadow = pDevice->GetDXVKDevice()->createImage(imageInfo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

      viewInfo.layerIndex = 0u;
      viewInfo.mipIndex = 0u;
    }

    if (viewInfo.usage == VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
      viewInfo.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    for (uint32_t i = 0; aspectMask && i < m_views.size(); i++) {
      viewInfo.aspects = vk::getNextAspect(aspectMask);

      if (viewInfo.aspects != VK_IMAGE_ASPECT_COLOR_BIT)
        viewInfo.format = formatFamily.Formats[i];

      m_views[i] = (m_shadow ? m_shadow : m_image)->createView(viewInfo);
    }

    m_format = resourceDesc.Format;
  }


  D3D11VideoProcessorView::~D3D11VideoProcessorView() {

  }


  D3D11VideoProcessorInputView::D3D11VideoProcessorInputView(
          D3D11Device*            pDevice,
          ID3D11Resource*         pResource,
    const D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC& Desc)
  : D3D11DeviceChild<ID3D11VideoProcessorInputView>(pDevice),
    m_common(pDevice, pResource, CreateViewInfo(Desc)),
    m_desc(Desc), m_destructionNotifier(this) {

  }


  D3D11VideoProcessorInputView::~D3D11VideoProcessorInputView() {

  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorInputView::QueryInterface(
          REFIID                  riid,
          void**                  ppvObject) {
    if (riid == __uuidof(IUnknown)
     || riid == __uuidof(ID3D11DeviceChild)
     || riid == __uuidof(ID3D11View)
     || riid == __uuidof(ID3D11VideoProcessorInputView)) {
      *ppvObject = ref(this);
      return S_OK;
    }

    if (riid == __uuidof(ID3DDestructionNotifier)) {
      *ppvObject = ref(&m_destructionNotifier);
      return S_OK;
    }

    if (logQueryInterfaceError(__uuidof(ID3D11VideoProcessorInputView), riid)) {
      Logger::warn("D3D11VideoProcessorInputView::QueryInterface: Unknown interface query");
      Logger::warn(str::format(riid));
    }

    return E_NOINTERFACE;
  }


  void STDMETHODCALLTYPE D3D11VideoProcessorInputView::GetResource(
          ID3D11Resource**        ppResource) {
    *ppResource = m_common.GetResource();
  }


  void STDMETHODCALLTYPE D3D11VideoProcessorInputView::GetDesc(
          D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC* pDesc) {
    *pDesc = m_desc;
  }


  DxvkImageViewKey D3D11VideoProcessorInputView::CreateViewInfo(
    const D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC& Desc) {
    DxvkImageViewKey viewInfo = { };
    viewInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT;

    switch (Desc.ViewDimension) {
      case D3D11_VPIV_DIMENSION_TEXTURE2D:
        viewInfo.viewType   = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.mipIndex   = Desc.Texture2D.MipSlice;
        viewInfo.mipCount   = 1;
        viewInfo.layerIndex = Desc.Texture2D.ArraySlice;
        viewInfo.layerCount = 1;
        break;

      case D3D11_VPIV_DIMENSION_UNKNOWN:
        throw DxvkError("Invalid view dimension");
    }

    return viewInfo;
  }


  D3D11VideoProcessorOutputView::D3D11VideoProcessorOutputView(
          D3D11Device*            pDevice,
          ID3D11Resource*         pResource,
    const D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC& Desc)
  : D3D11DeviceChild<ID3D11VideoProcessorOutputView>(pDevice),
    m_common(pDevice, pResource, CreateViewInfo(Desc)),
    m_desc(Desc), m_destructionNotifier(this) {

  }


  D3D11VideoProcessorOutputView::~D3D11VideoProcessorOutputView() {

  }


  HRESULT STDMETHODCALLTYPE D3D11VideoProcessorOutputView::QueryInterface(
          REFIID                  riid,
          void**                  ppvObject) {
    if (riid == __uuidof(IUnknown)
     || riid == __uuidof(ID3D11DeviceChild)
     || riid == __uuidof(ID3D11View)
     || riid == __uuidof(ID3D11VideoProcessorOutputView)) {
      *ppvObject = ref(this);
      return S_OK;
    }

    if (riid == __uuidof(ID3DDestructionNotifier)) {
      *ppvObject = ref(&m_destructionNotifier);
      return S_OK;
    }

    if (logQueryInterfaceError(__uuidof(ID3D11VideoProcessorOutputView), riid)) {
      Logger::warn("D3D11VideoProcessorOutputView::QueryInterface: Unknown interface query");
      Logger::warn(str::format(riid));
    }

    return E_NOINTERFACE;
  }


  void STDMETHODCALLTYPE D3D11VideoProcessorOutputView::GetResource(
          ID3D11Resource**        ppResource) {
    *ppResource = m_common.GetResource();
  }


  void STDMETHODCALLTYPE D3D11VideoProcessorOutputView::GetDesc(
          D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC* pDesc) {
    *pDesc = m_desc;
  }


  DxvkImageViewKey D3D11VideoProcessorOutputView::CreateViewInfo(
    const D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC& Desc) {
    DxvkImageViewKey viewInfo = { };
    viewInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    switch (Desc.ViewDimension) {
      case D3D11_VPOV_DIMENSION_TEXTURE2D:
        viewInfo.viewType   = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.mipIndex   = Desc.Texture2D.MipSlice;
        viewInfo.mipCount   = 1;
        viewInfo.layerIndex = 0;
        viewInfo.layerCount = 1;
        break;

      case D3D11_VPOV_DIMENSION_TEXTURE2DARRAY:
        viewInfo.viewType   = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        viewInfo.mipIndex   = Desc.Texture2DArray.MipSlice;
        viewInfo.mipCount   = 1;
        viewInfo.layerIndex = Desc.Texture2DArray.FirstArraySlice;
        viewInfo.layerCount = Desc.Texture2DArray.ArraySize;
        break;

      case D3D11_VPOV_DIMENSION_UNKNOWN:
        throw DxvkError("Invalid view dimension");
    }

    return viewInfo;
  }




  D3D11VideoContext::D3D11VideoContext(
          D3D11ImmediateContext*  pContext,
    const Rc<DxvkDevice>&         Device)
  : m_ctx(pContext), m_device(Device) {

  }


  D3D11VideoContext::~D3D11VideoContext() {

  }


  ULONG STDMETHODCALLTYPE D3D11VideoContext::AddRef() {
    return m_ctx->AddRef();
  }


  ULONG STDMETHODCALLTYPE D3D11VideoContext::Release() {
    return m_ctx->Release();
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::QueryInterface(
          REFIID                  riid,
          void**                  ppvObject) {
    return m_ctx->QueryInterface(riid, ppvObject);
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::GetPrivateData(
          REFGUID                 Name,
          UINT*                   pDataSize,
          void*                   pData) {
    return m_ctx->GetPrivateData(Name, pDataSize, pData);
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::SetPrivateData(
          REFGUID                 Name,
          UINT                    DataSize,
    const void*                   pData)  {
    return m_ctx->SetPrivateData(Name, DataSize, pData);
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::SetPrivateDataInterface(
          REFGUID                 Name,
    const IUnknown*               pUnknown) {
    return m_ctx->SetPrivateDataInterface(Name, pUnknown);
  }


  void STDMETHODCALLTYPE D3D11VideoContext::GetDevice(
          ID3D11Device**          ppDevice) {
    return m_ctx->GetDevice(ppDevice);
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::DecoderExtension(
          ID3D11VideoDecoder*             pDecoder,
    const D3D11_VIDEO_DECODER_EXTENSION*  pExtension) {
    static bool s_errorShown = false;

    if (!std::exchange(s_errorShown, true))
      Logger::warn("D3D11VideoContext::DecoderExtension: Stub");

    return E_NOTIMPL;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputTargetRect(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL                            Enable,
    const RECT*                           pRect) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetOutputTargetRect: Stub.");

    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();
    state->outputTargetRectEnabled = Enable;

    if (Enable)
      state->outputTargetRect = *pRect;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputBackgroundColor(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL                            YCbCr,
    const D3D11_VIDEO_COLOR*              pColor) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetOutputBackgroundColor: Stub");

    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();
    state->outputBackgroundColorIsYCbCr = YCbCr;
    state->outputBackgroundColor = *pColor;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputColorSpace(
          ID3D11VideoProcessor*           pVideoProcessor,
    const D3D11_VIDEO_PROCESSOR_COLOR_SPACE *pColorSpace) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();
    state->outputColorSpace = *pColorSpace;
    state->outputColorSpace1.reset();
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputAlphaFillMode(
          ID3D11VideoProcessor*           pVideoProcessor,
          D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE AlphaFillMode,
          UINT                            StreamIndex) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetOutputAlphaFillMode: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputConstriction(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL                            Enable,
          SIZE                            Size) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetOutputConstriction: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputStereoMode(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL                            Enable) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();
    state->outputStereoModeEnabled = Enable;

    if (Enable)
      Logger::err("D3D11VideoContext: Stereo output not supported");
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputExtension(
          ID3D11VideoProcessor*           pVideoProcessor,
    const GUID*                           pExtensionGuid,
          UINT                            DataSize,
          void*                           pData) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetOutputExtension: Stub");

    return E_NOTIMPL;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamFrameFormat(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          D3D11_VIDEO_FRAME_FORMAT        Format) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    state->frameFormat = Format;

    if (Format != D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE)
      Logger::err(str::format("D3D11VideoContext: Unsupported frame format: ", Format));
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamColorSpace(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
    const D3D11_VIDEO_PROCESSOR_COLOR_SPACE *pColorSpace) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    state->colorSpace = *pColorSpace;
    state->colorSpace1.reset();
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamOutputRate(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          D3D11_VIDEO_PROCESSOR_OUTPUT_RATE Rate,
          BOOL                            Repeat,
    const DXGI_RATIONAL*                  CustomRate) {
    Logger::warn(str::format("D3D11VideoContext::VideoProcessorSetStreamOutputRate: Stub, Rate ", Rate));
    if (CustomRate)
      Logger::warn(str::format("CustomRate ", CustomRate->Numerator, "/", CustomRate->Denominator));
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamSourceRect(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable,
    const RECT*                           pRect) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetStreamSourceRect: Stub.");

    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    state->srcRectEnabled = Enable;

    if (Enable)
      state->srcRect = *pRect;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamDestRect(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable,
    const RECT*                           pRect) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    state->dstRectEnabled = Enable;

    if (Enable)
      state->dstRect = *pRect;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamAlpha(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable,
          FLOAT                           Alpha) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetStreamAlpha: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamPalette(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          UINT                            EntryCount,
    const UINT*                           pEntries) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetStreamPalette: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamPixelAspectRatio(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable,
    const DXGI_RATIONAL*                  pSrcAspectRatio,
    const DXGI_RATIONAL*                  pDstAspectRatio) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetStreamPixelAspectRatio: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamLumaKey(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable,
          FLOAT                           Lower,
          FLOAT                           Upper) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetStreamLumaKey: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamStereoFormat(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable,
          D3D11_VIDEO_PROCESSOR_STEREO_FORMAT Format,
          BOOL                            LeftViewFrame0,
          BOOL                            BaseViewFrame0,
          D3D11_VIDEO_PROCESSOR_STEREO_FLIP_MODE FlipMode,
          int                             MonoOffset) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetStreamStereoFormat: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamAutoProcessingMode(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    state->autoProcessingEnabled = Enable;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamFilter(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          D3D11_VIDEO_PROCESSOR_FILTER    Filter,
          BOOL                            Enable,
          int                             Level) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetStreamFilter: Stub");
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamExtension(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
    const GUID*                           pExtensionGuid,
          UINT                            DataSize,
          void*                           pData) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorSetStreamExtension: Stub");

    return E_NOTIMPL;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamRotation(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable,
          D3D11_VIDEO_PROCESSOR_ROTATION  Rotation) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    state->rotationEnabled = Enable;
    state->rotation = Rotation;

    if (Enable && Rotation != D3D11_VIDEO_PROCESSOR_ROTATION_IDENTITY)
      Logger::err(str::format("D3D11VideoContext: Unsupported rotation: ", Rotation));
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputTargetRect(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL*                           pEnabled,
          RECT*                           pRect) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();

    if (pEnabled)
      *pEnabled = state->outputTargetRectEnabled;

    if (pRect)
      *pRect = state->outputTargetRect;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputBackgroundColor(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL*                           pYCbCr,
          D3D11_VIDEO_COLOR*              pColor) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();
    
    if (pYCbCr)
      *pYCbCr = state->outputBackgroundColorIsYCbCr;

    if (pColor)
      *pColor = state->outputBackgroundColor;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputColorSpace(
          ID3D11VideoProcessor*           pVideoProcessor,
          D3D11_VIDEO_PROCESSOR_COLOR_SPACE* pColorSpace) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();

    if (pColorSpace)
      *pColorSpace = state->outputColorSpace;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputAlphaFillMode(
          ID3D11VideoProcessor*           pVideoProcessor,
          D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE* pAlphaFillMode,
          UINT*                           pStreamIndex) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetOutputAlphaFillMode: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputConstriction(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL*                           pEnabled,
          SIZE*                           pSize) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetOutputConstriction: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputStereoMode(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL*                           pEnabled) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();

    if (pEnabled)
      *pEnabled = state->outputStereoModeEnabled;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputExtension(
          ID3D11VideoProcessor*           pVideoProcessor,
    const GUID*                           pExtensionGuid,
          UINT                            DataSize,
          void*                           pData) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetOutputExtension: Stub");

    return E_NOTIMPL;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamFrameFormat(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          D3D11_VIDEO_FRAME_FORMAT*       pFormat) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    if (pFormat)
      *pFormat = state->frameFormat;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamColorSpace(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          D3D11_VIDEO_PROCESSOR_COLOR_SPACE* pColorSpace) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    if (pColorSpace)
      *pColorSpace = state->colorSpace;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamOutputRate(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          D3D11_VIDEO_PROCESSOR_OUTPUT_RATE* pRate,
          BOOL*                           pRepeat,
          DXGI_RATIONAL*                  pCustomRate) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetStreamOutputRate: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamSourceRect(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnabled,
          RECT*                           pRect) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    if (pEnabled)
      *pEnabled = state->srcRectEnabled;

    if (pRect)
      *pRect = state->srcRect;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamDestRect(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnabled,
          RECT*                           pRect) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    if (pEnabled)
      *pEnabled = state->dstRectEnabled;

    if (pRect)
      *pRect = state->dstRect;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamAlpha(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnabled,
          FLOAT*                          pAlpha) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetStreamAlpha: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamPalette(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          UINT                            EntryCount,
          UINT*                           pEntries) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetStreamPalette: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamPixelAspectRatio(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnabled,
          DXGI_RATIONAL*                  pSrcAspectRatio,
          DXGI_RATIONAL*                  pDstAspectRatio) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetStreamPixelAspectRatio: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamLumaKey(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnabled,
          FLOAT*                          pLower,
          FLOAT*                          pUpper) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetStreamLumaKey: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamStereoFormat(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnabled,
          D3D11_VIDEO_PROCESSOR_STEREO_FORMAT* pFormat,
          BOOL*                           pLeftViewFrame0,
          BOOL*                           pBaseViewFrame0,
          D3D11_VIDEO_PROCESSOR_STEREO_FLIP_MODE* pFlipMode,
          int*                            pMonoOffset) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetStreamStereoFormat: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamAutoProcessingMode(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnabled) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    *pEnabled = state->autoProcessingEnabled;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamFilter(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          D3D11_VIDEO_PROCESSOR_FILTER    Filter,
          BOOL*                           pEnabled,
          int*                            pLevel) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetStreamFilter: Stub");
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamExtension(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
    const GUID*                           pExtensionGuid,
          UINT                            DataSize,
          void*                           pData) {
    static bool errorShown = false;

    if (!std::exchange(errorShown, true))
      Logger::warn("D3D11VideoContext::VideoProcessorGetStreamExtension: Stub");

    return E_NOTIMPL;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamRotation(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnable,
          D3D11_VIDEO_PROCESSOR_ROTATION* pRotation) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    if (pEnable)
      *pEnable = state->rotationEnabled;

    if (pRotation)
      *pRotation = state->rotation;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorBlt(
          ID3D11VideoProcessor*           pVideoProcessor,
          ID3D11VideoProcessorOutputView* pOutputView,
          UINT                            FrameIdx,
          UINT                            StreamCount,
    const D3D11_VIDEO_PROCESSOR_STREAM*   pStreams) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    if (!pVideoProcessor || !pOutputView || StreamCount > D3D11_VK_VIDEO_STREAM_COUNT || (StreamCount && !pStreams))
      return E_INVALIDARG;

    auto videoProcessor = static_cast<D3D11VideoProcessor*>(pVideoProcessor);

    auto& outputView = static_cast<D3D11VideoProcessorOutputView*>(pOutputView)->GetCommon();
    const auto& views = outputView.GetViews();

    bool hasStreamsEnabled = false;

    // Validate all conversions before changing context state or writing any plane.
    ColorTransform transforms[D3D11_VK_VIDEO_STREAM_COUNT];
    for (uint32_t i = 0; i < StreamCount; i++) {
      if (!pStreams[i].Enable)
        continue;

      auto stream = videoProcessor->GetStreamState(i);
      if (!stream || !pStreams[i].pInputSurface)
        return E_INVALIDARG;

      auto& input = static_cast<D3D11VideoProcessorInputView*>(pStreams[i].pInputSurface)->GetCommon();
      if (!GetColorTransform(*stream, *videoProcessor->GetState(), input, outputView, transforms[i]))
        return E_NOTIMPL;
    }

    m_ctx->EmitCs([] (DxvkContext* ctx) {
      ctx->beginDebugLabel(vk::makeLabel(0x59eaff, "Video blit"));
    });

    for (uint32_t vi = 0; vi < views.size(); vi++) {
      if (!views[vi])
        continue;

      bool outputBound = false;

      // Resetting and restoring all context state incurs
      // a lot of overhead, so only do it as necessary
      for (uint32_t i = 0; i < StreamCount; i++) {
        auto streamState = videoProcessor->GetStreamState(i);

        if (!pStreams[i].Enable)
          continue;

        if (!hasStreamsEnabled) {
          m_ctx->ResetDirtyTracking();
          m_ctx->ResetCommandListState();

          CopyBaseImageToShadow(outputView);

          hasStreamsEnabled = true;
        }

        if (!outputBound) {
          BindOutputView(views[vi], views[0]);
          outputBound = true;
        }

        if (!views[1])
          m_exportMode = ExportRGBA;
        else if (!vi)
          m_exportMode = ExportY;
        else
          m_exportMode = ExportCbCr;

        BlitStream(transforms[i], streamState, &pStreams[i]);
      }
    }

    if (hasStreamsEnabled) {
      CopyShadowToBaseImage(outputView);

      UnbindResources();

      m_ctx->RestoreCommandListState();
    }

    m_ctx->EmitCs([] (DxvkContext* ctx) {
      ctx->endDebugLabel();
    });

    return S_OK;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::NegotiateCryptoSessionKeyExchange(
          ID3D11CryptoSession*            pSession,
          UINT                            DataSize,
          void*                           pData) {
    Logger::warn("D3D11VideoContext::NegotiateCryptoSessionKeyExchange: Stub");
    return E_NOTIMPL;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::EncryptionBlt(
          ID3D11CryptoSession*            pSession,
          ID3D11Texture2D*                pSrcSurface,
          ID3D11Texture2D*                pDstSurface,
          UINT                            IVSize,
          void*                           pIV) {
    Logger::warn("D3D11VideoContext::EncryptionBlt: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::DecryptionBlt(
          ID3D11CryptoSession*            pSession,
          ID3D11Texture2D*                pSrcSurface,
          ID3D11Texture2D*                pDstSurface,
          D3D11_ENCRYPTED_BLOCK_INFO*     pBlockInfo,
          UINT                            KeySize,
    const void*                           pKey,
          UINT                            IVSize,
          void*                           pIV) {
    Logger::warn("D3D11VideoContext::DecryptionBlt: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::StartSessionKeyRefresh(
          ID3D11CryptoSession*            pSession,
          UINT                            RandomNumberSize,
          void*                           pRandomNumber) {
    Logger::warn("D3D11VideoContext::StartSessionKeyRefresh: Stub");
  }


  void STDMETHODCALLTYPE D3D11VideoContext::FinishSessionKeyRefresh(
          ID3D11CryptoSession*            pSession) {
    Logger::warn("D3D11VideoContext::FinishSessionKeyRefresh: Stub");
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::GetEncryptionBltKey(
          ID3D11CryptoSession*            pSession,
          UINT                            KeySize,
          void*                           pKey) {
    Logger::warn("D3D11VideoContext::GetEncryptionBltKey: Stub");
    return E_NOTIMPL;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::NegotiateAuthenticatedChannelKeyExchange(
          ID3D11AuthenticatedChannel*     pChannel,
          UINT                            DataSize,
          void*                           pData) {
    Logger::warn("D3D11VideoContext::NegotiateAuthenticatedChannelKeyExchange: Stub");
    return E_NOTIMPL;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::QueryAuthenticatedChannel(
          ID3D11AuthenticatedChannel*     pChannel,
          UINT                            InputSize,
    const void*                           pInput,
          UINT                            OutputSize,
          void*                           pOutput) {
    Logger::warn("D3D11VideoContext::QueryAuthenticatedChannel: Stub");
    return E_NOTIMPL;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::ConfigureAuthenticatedChannel(
          ID3D11AuthenticatedChannel*     pChannel,
          UINT                            InputSize,
    const void*                           pInput,
          D3D11_AUTHENTICATED_CONFIGURE_OUTPUT* pOutput) {
    Logger::warn("D3D11VideoContext::ConfigureAuthenticatedChannel: Stub");
    return E_NOTIMPL;
  }


  static DXGI_COLOR_SPACE_TYPE GetRgbColorSpace(D3D11_VIDEO_PROCESSOR_COLOR_SPACE space) {
    return space.RGB_Range ? DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709
                           : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
  }


  static DXGI_COLOR_SPACE_TYPE GetYCbCrColorSpace(D3D11_VIDEO_PROCESSOR_COLOR_SPACE space) {
    bool studio = space.Nominal_Range == D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;

    if (space.YCbCr_Matrix)
      return studio ? DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709;
    else
      return studio ? DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601;
  }


  // Legacy getters only describe the range and the 601/709 matrix.
  // Keep the exact DXGI value for blits until the next legacy setter.
  static D3D11_VIDEO_PROCESSOR_COLOR_SPACE GetLegacyColorSpace(DXGI_COLOR_SPACE_TYPE space) {
    auto info = DecodeColorSpace(space);
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE result = { };

    if (info.isYCbCr()) {
      result.YCbCr_Matrix = space == DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709
                         || space == DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709;
      result.Nominal_Range = info.studio
        ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235
        : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
    } else {
      result.RGB_Range = info.studio;
    }

    return result;
  }


  bool D3D11VideoContext::GetColorTransform(
    const D3D11VideoProcessorStreamState& stream,
    const D3D11VideoProcessorState&       output,
    const D3D11VideoProcessorView&        src,
    const D3D11VideoProcessorView&        dst,
          ColorTransform&                 transform) {
    auto srcFormat = src.GetFormat();
    auto dstFormat = dst.GetFormat();
    const bool srcYuv = src.IsYCbCr();
    const bool dstYuv = dst.IsYCbCr();

    if (!stream.colorSpace1 && !output.outputColorSpace1) {
      if (srcYuv && !dstYuv)
        ApplyYCbCrMatrix(transform.matrix, stream.colorSpace.YCbCr_Matrix);

      if (stream.colorSpace.Nominal_Range) {
        transform.yMin = 16.0f / 255.0f;
        transform.yMax = 235.0f / 255.0f;
      }
      return true;
    }

    auto in = DecodeColorSpace(stream.colorSpace1.value_or(srcYuv
      ? GetYCbCrColorSpace(stream.colorSpace) : GetRgbColorSpace(stream.colorSpace)));
    auto out = DecodeColorSpace(output.outputColorSpace1.value_or(dstYuv
      ? GetYCbCrColorSpace(output.outputColorSpace) : GetRgbColorSpace(output.outputColorSpace)));

    switch (GetVideoConversion(srcFormat, dstFormat, in, out)) {
      case VideoConversion::Unsupported:
        return false;

      case VideoConversion::Approximate: {
        // Applications written against the legacy context may submit a blit
        // without checking conversion support. Preserve the source matrix
        // and range without claiming gamut conversion or tone mapping.
        static std::atomic_flag warned = ATOMIC_FLAG_INIT;
        if (!warned.test_and_set(std::memory_order_relaxed))
          Logger::warn("D3D11: Using matrix and range conversion only for unsupported video colour spaces.");
        break;
      }

      case VideoConversion::Matrix:
        if (dstYuv || (in.space == out.space && !in.studio))
          return true;
        break;
    }

    auto& m = transform.matrix;
    if (srcYuv) {
      // The shader fetches Cr, Y, Cb in that order. P010 and P016 use
      // 16-bit UNORM plane views, with six padding bits for P010.
      bool p010 = srcFormat == DXGI_FORMAT_P010;
      bool wide = p010 || srcFormat == DXGI_FORMAT_P016;
      float unit = wide ? 256.0f / 65535.0f : 1.0f / 255.0f;
      float scale = in.studio ? 1.0f / (224.0f * unit) : (p010 ? 65535.0f / 65472.0f : 1.0f);
      transform.yMin = in.studio ? 16.0f * unit : 0.0f;
      transform.yMax = in.studio ? 235.0f * unit : 1.0f / scale;

      float kg = 1.0f - in.kr - in.kb;
      m[0][0] = 2.0f * (1.0f - in.kr) * scale;
      m[2][2] = 2.0f * (1.0f - in.kb) * scale;
      m[1][0] = -in.kr * m[0][0] / kg;
      m[1][2] = -in.kb * m[2][2] / kg;
      for (auto& row : m) {
        row[1] = 1.0f;
        row[3] = -128.0f * unit * (row[0] + row[2]);
      }

      // The AYUV view swizzles packed bytes to Cr, Y, Cb, A. Only planar
      // samples have their luma normalized separately in the shader.
      if (srcFormat == DXGI_FORMAT_AYUV && in.studio) {
        for (auto& row : m) {
          row[1] = 255.0f / 219.0f;
          row[3] -= 16.0f / 219.0f;
        }
      }
    } else if (in.studio) {
      float unit = srcFormat == DXGI_FORMAT_R10G10B10A2_UNORM ? 4.0f / 1023.0f : 1.0f / 255.0f;
      for (uint32_t i = 0; i < 3; i++) {
        m[i][i] = 1.0f / (219.0f * unit);
        m[i][3] = -16.0f / 219.0f;
      }
    }

    if (out.studio) {
      float unit = dstFormat == DXGI_FORMAT_R10G10B10A2_UNORM ? 4.0f / 1023.0f : 1.0f / 255.0f;
      for (auto& row : m) {
        for (auto& value : row)
          value *= 219.0f * unit;
        row[3] += 16.0f * unit;
      }
    }

    return true;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::GetDataForNewHardwareKey(
          ID3D11CryptoSession*            pSession,
          UINT                            InputSize,
    const void*                           pInput,
          UINT64*                         pOutput) {
    return E_NOTIMPL;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::CheckCryptoSessionStatus(
          ID3D11CryptoSession*            pSession,
          D3D11_CRYPTO_SESSION_STATUS*    pStatus) {
    return E_NOTIMPL;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::DecoderEnableDownsampling(
          ID3D11VideoDecoder*             pDecoder,
          DXGI_COLOR_SPACE_TYPE           InputColorSpace,
    const D3D11_VIDEO_SAMPLE_DESC*        pOutputDesc,
          UINT                            ReferenceFrameCount) {
    return E_NOTIMPL;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::DecoderUpdateDownsampling(
          ID3D11VideoDecoder*             pDecoder,
    const D3D11_VIDEO_SAMPLE_DESC*        pOutputDesc) {
    return E_NOTIMPL;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputColorSpace1(
          ID3D11VideoProcessor*           pVideoProcessor,
          DXGI_COLOR_SPACE_TYPE           ColorSpace) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();
    state->outputColorSpace = GetLegacyColorSpace(ColorSpace);
    state->outputColorSpace1 = ColorSpace;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetOutputShaderUsage(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL                            ShaderUsage) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();
    state->outputShaderUsage = ShaderUsage;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputColorSpace1(
          ID3D11VideoProcessor*           pVideoProcessor,
          DXGI_COLOR_SPACE_TYPE*          pColorSpace) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();

    if (pColorSpace)
      *pColorSpace = state->outputColorSpace1.value_or(GetRgbColorSpace(state->outputColorSpace));
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetOutputShaderUsage(
          ID3D11VideoProcessor*           pVideoProcessor,
          BOOL*                           pShaderUsage) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetState();

    if (pShaderUsage)
      *pShaderUsage = state->outputShaderUsage;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamColorSpace1(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          DXGI_COLOR_SPACE_TYPE           ColorSpace) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    state->colorSpace = GetLegacyColorSpace(ColorSpace);
    state->colorSpace1 = ColorSpace;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorSetStreamMirror(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL                            Enable,
          BOOL                            FlipHorizontal,
          BOOL                            FlipVertical) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    state->mirrorEnabled = Enable;
    state->mirrorHorizontal = FlipHorizontal;
    state->mirrorVertical = FlipVertical;
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamColorSpace1(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          DXGI_COLOR_SPACE_TYPE*          pColorSpace) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (state && pColorSpace)
      *pColorSpace = state->colorSpace1.value_or(GetYCbCrColorSpace(state->colorSpace));
  }


  void STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetStreamMirror(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            StreamIndex,
          BOOL*                           pEnable,
          BOOL*                           pFlipHorizontal,
          BOOL*                           pFlipVertical) {
    D3D10DeviceLock lock = m_ctx->LockContext();

    auto state = static_cast<D3D11VideoProcessor*>(pVideoProcessor)->GetStreamState(StreamIndex);

    if (!state)
      return;

    if (pEnable)
      *pEnable = state->mirrorEnabled;

    if (pFlipHorizontal)
      *pFlipHorizontal = state->mirrorHorizontal;

    if (pFlipVertical)
      *pFlipVertical = state->mirrorVertical;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoContext::VideoProcessorGetBehaviorHints(
          ID3D11VideoProcessor*           pVideoProcessor,
          UINT                            OutputWidth,
          UINT                            OutputHeight,
          DXGI_FORMAT                     OutputFormat,
          UINT                            StreamCount,
    const D3D11_VIDEO_PROCESSOR_STREAM_BEHAVIOR_HINT* pStreams,
          UINT*                           pBehaviorHints) {
    if (!pVideoProcessor || !pBehaviorHints || StreamCount > D3D11_VK_VIDEO_STREAM_COUNT || (StreamCount && !pStreams))
      return E_INVALIDARG;

    *pBehaviorHints = 0u;
    return S_OK;
  }


  void D3D11VideoContext::ApplyColorMatrix(float pDst[3][4], const float pSrc[3][4]) {
    float result[3][4];

    for (uint32_t i = 0; i < 3; i++) {
      for (uint32_t j = 0; j < 4; j++) {
        result[i][j] = pSrc[i][0] * pDst[0][j]
                     + pSrc[i][1] * pDst[1][j]
                     + pSrc[i][2] * pDst[2][j]
                     + pSrc[i][3] * float(j == 3);
      }
    }

    memcpy(pDst, &result[0][0], sizeof(result));
  }


  void D3D11VideoContext::ApplyYCbCrMatrix(float pColorMatrix[3][4], bool UseBt709) {
    static const float pretransform[3][4] = {
      { 0.0f, 1.0f, 0.0f,  0.0f },
      { 0.0f, 0.0f, 1.0f, -0.5f },
      { 1.0f, 0.0f, 0.0f, -0.5f },
    };

    static const float bt601[3][4] = {
      { 1.0f,  0.000000f,  1.402000f, 0.0f },
      { 1.0f, -0.344136f, -0.714136f, 0.0f },
      { 1.0f,  1.772000f,  0.000000f, 0.0f },
    };

    static const float bt709[3][4] = {
      { 1.0f,  0.000000f,  1.574800f, 0.0f },
      { 1.0f, -0.187324f, -0.468124f, 0.0f },
      { 1.0f,  1.855600f,  0.000000f, 0.0f },
    };

    ApplyColorMatrix(pColorMatrix, pretransform);
    ApplyColorMatrix(pColorMatrix, UseBt709 ? bt709 : bt601);
  }


  void D3D11VideoContext::BindOutputView(
          Rc<DxvkImageView>               View,
          Rc<DxvkImageView>               FirstView) {
    VkExtent3D viewExtent = View->mipLevelExtent(0);
    m_dstExtent = { viewExtent.width, viewExtent.height };

    VkExtent3D firstExtent = FirstView->mipLevelExtent(0);
    m_dstSizeFact[0] = (float) viewExtent.width  / (float) firstExtent.width;
    m_dstSizeFact[1] = (float) viewExtent.height / (float) firstExtent.height;

    m_ctx->EmitCs([
      cView   = std::move(View)
    ] (DxvkContext* ctx) {
      DxvkImageUsageInfo usage = { };
      usage.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
      usage.stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      usage.access = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

      if (!ctx->ensureImageCompatibility(cView->image(), usage)) {
        Logger::err("D3D11: Failed to relocate video output view");
        return;
      }

      DxvkRenderTargets rt;
      rt.color[0].view = cView;

      ctx->bindRenderTargets(std::move(rt), 0u);

      DxvkInputAssemblyState iaState(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, false);
      ctx->setInputAssemblyState(iaState);
    });
  }


  void D3D11VideoContext::BlitStream(
    const ColorTransform&                 transform,
    const D3D11VideoProcessorStreamState* pStreamState,
    const D3D11_VIDEO_PROCESSOR_STREAM*   pStream) {
    CreateResources();

    if (pStream->PastFrames || pStream->FutureFrames)
      Logger::err("D3D11VideoContext: Ignoring non-zero PastFrames and FutureFrames");

    if (pStream->OutputIndex)
      Logger::err("D3D11VideoContext: Ignoring non-zero OutputIndex");

    if (pStream->InputFrameOrField)
      Logger::err("D3D11VideoContext: Ignoring non-zero InputFrameOrField");

    auto& view = static_cast<D3D11VideoProcessorInputView*>(pStream->pInputSurface)->GetCommon();

    CopyBaseImageToShadow(view);

    m_ctx->EmitCs([this,
      cStreamState  = *pStreamState,
      cImage        = view.GetImage(),
      cViews        = view.GetViews(),
      cTransform    = transform,
      cDstExtent    = m_dstExtent,
      cDstSizeFactX = m_dstSizeFact[0],
      cDstSizeFactY = m_dstSizeFact[1],
      cExportMode   = m_exportMode
    ] (DxvkContext* ctx) {
      DxvkImageUsageInfo usage = { };
      usage.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
      usage.stages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
      usage.access = VK_ACCESS_SHADER_READ_BIT;

      if (!ctx->ensureImageCompatibility(cImage, usage)) {
        Logger::err("D3D11: Failed to relocate video input view");
        return;
      }

      VkViewport viewport;
      viewport.x        = 0.0f;
      viewport.y        = 0.0f;
      viewport.width    = float(cDstExtent.width);
      viewport.height   = float(cDstExtent.height);
      viewport.minDepth = 0.0f;
      viewport.maxDepth = 1.0f;

      VkRect2D scissor;
      scissor.offset = { 0, 0 };
      scissor.extent = cDstExtent;

      if (cStreamState.dstRectEnabled) {
        viewport.x      = cDstSizeFactX * float(cStreamState.dstRect.left);
        viewport.y      = cDstSizeFactY * float(cStreamState.dstRect.top);
        viewport.width  = cDstSizeFactX * float(cStreamState.dstRect.right) - viewport.x;
        viewport.height = cDstSizeFactY * float(cStreamState.dstRect.bottom) - viewport.y;
      }

      VkExtent3D viewExtent = cViews[0]->mipLevelExtent(0);

      VkRect2D srcRect;
      srcRect.offset = { 0, 0 };
      srcRect.extent = { viewExtent.width, viewExtent.height };

      if (cStreamState.srcRectEnabled) {
        srcRect.offset.x      = cStreamState.srcRect.left;
        srcRect.offset.y      = cStreamState.srcRect.top;
        srcRect.extent.width  = cStreamState.srcRect.right - srcRect.offset.x;
        srcRect.extent.height = cStreamState.srcRect.bottom - srcRect.offset.y;
      }

      UboData uboData = { };
      memcpy(uboData.colorMatrix, cTransform.matrix, sizeof(uboData.colorMatrix));
      uboData.coordMatrix[0][0] = float(srcRect.extent.width) / float(viewExtent.width);
      uboData.coordMatrix[1][1] = float(srcRect.extent.height) / float(viewExtent.height);
      uboData.coordMatrix[2][0] = float(srcRect.offset.x) / float(viewExtent.width);
      uboData.coordMatrix[2][1] = float(srcRect.offset.y) / float(viewExtent.height);
      uboData.srcRect = srcRect;
      uboData.yMin = cTransform.yMin;
      uboData.yMax = cTransform.yMax;
      uboData.isPlanar = cViews[1] != nullptr;
      uboData.exportMode = cExportMode;

      // Mirror within the cropped source rectangle before sampling.
      if (cStreamState.mirrorEnabled) {
        if (cStreamState.mirrorHorizontal) {
          uboData.coordMatrix[2][0] += uboData.coordMatrix[0][0];
          uboData.coordMatrix[0][0] *= -1.0f;
        }

        if (cStreamState.mirrorVertical) {
          uboData.coordMatrix[2][1] += uboData.coordMatrix[1][1];
          uboData.coordMatrix[1][1] *= -1.0f;
        }
      }

      Rc<DxvkResourceAllocation> uboSlice = m_ubo->allocateStorage();
      memcpy(uboSlice->mapPtr(), &uboData, sizeof(uboData));

      DxvkViewport vp = { viewport, scissor };

      ctx->invalidateBuffer(m_ubo, std::move(uboSlice));
      ctx->setViewports(1, &vp);

      ctx->bindShader<VK_SHADER_STAGE_VERTEX_BIT>(Rc<DxvkShader>(m_vs));
      ctx->bindShader<VK_SHADER_STAGE_FRAGMENT_BIT>(Rc<DxvkShader>(m_fs));

      ctx->bindUniformBuffer(VK_SHADER_STAGE_FRAGMENT_BIT, 0, DxvkBufferSlice(m_ubo));

      for (uint32_t i = 0; i < cViews.size(); i++)
        ctx->bindResourceImageView(VK_SHADER_STAGE_FRAGMENT_BIT, 1 + i, Rc<DxvkImageView>(cViews[i]));

      VkDrawIndirectCommand draw = { };
      draw.vertexCount   = 3u;
      draw.instanceCount = 1u;

      ctx->draw(1, &draw);

      for (uint32_t i = 0; i < cViews.size(); i++)
        ctx->bindResourceImageView(VK_SHADER_STAGE_FRAGMENT_BIT, 1 + i, nullptr);
    });
  }


  void D3D11VideoContext::CopyBaseImageToShadow(
    const D3D11VideoProcessorView&        View) {
    auto shadow = View.GetShadow();

    if (!shadow)
      return;

    VkImageSubresourceLayers imageLayers = View.GetImageSubresource();

    VkImageSubresourceLayers shadowLayers = { };
    shadowLayers.aspectMask = imageLayers.aspectMask;
    shadowLayers.layerCount = imageLayers.layerCount;

    m_ctx->SyncImage(shadow, shadowLayers, View.GetImage(), imageLayers);
  }


  void D3D11VideoContext::CopyShadowToBaseImage(
    const D3D11VideoProcessorView&        View) {
    auto shadow = View.GetShadow();

    if (!shadow)
      return;

    VkImageSubresourceLayers imageLayers = View.GetImageSubresource();

    VkImageSubresourceLayers shadowLayers = { };
    shadowLayers.aspectMask = imageLayers.aspectMask;
    shadowLayers.layerCount = imageLayers.layerCount;

    m_ctx->SyncImage(View.GetImage(), imageLayers, shadow, shadowLayers);
  }


  void D3D11VideoContext::CreateUniformBuffer() {
    DxvkBufferCreateInfo bufferInfo;
    bufferInfo.size = sizeof(UboData);
    bufferInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    bufferInfo.stages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    bufferInfo.access = VK_ACCESS_UNIFORM_READ_BIT;
    bufferInfo.debugName = "Video blit parameters";

    m_ubo = m_device->createBuffer(bufferInfo, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  }


  void D3D11VideoContext::CreateShaders() {
    const std::array<DxvkBindingInfo, 3> fsBindings = {{
      { 0u, 0u, 0u, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1u, VK_IMAGE_VIEW_TYPE_MAX_ENUM, VK_ACCESS_UNIFORM_READ_BIT, DxvkDescriptorFlag::UniformBuffer },
      { 0u, 1u, 1u, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,  1u, VK_IMAGE_VIEW_TYPE_2D,       VK_ACCESS_SHADER_READ_BIT },
      { 0u, 2u, 2u, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,  1u, VK_IMAGE_VIEW_TYPE_2D,       VK_ACCESS_SHADER_READ_BIT },
    }};

    DxvkSpirvShaderCreateInfo vsInfo = { };
    m_vs = new DxvkSpirvShader(vsInfo, d3d11_video_blit_vert);

    DxvkSpirvShaderCreateInfo fsInfo = { };
    fsInfo.bindingCount = fsBindings.size();
    fsInfo.bindings = fsBindings.data();
    m_fs = new DxvkSpirvShader(fsInfo, d3d11_video_blit_frag);
  }


  void D3D11VideoContext::CreateResources() {
    if (std::exchange(m_resourcesCreated, true))
      return;

    CreateUniformBuffer();
    CreateShaders();
  }


  void D3D11VideoContext::UnbindResources() {
    m_ctx->EmitCs([] (DxvkContext* ctx) {
      ctx->bindRenderTargets(DxvkRenderTargets(), 0u);

      ctx->bindShader<VK_SHADER_STAGE_VERTEX_BIT>(nullptr);
      ctx->bindShader<VK_SHADER_STAGE_FRAGMENT_BIT>(nullptr);

      ctx->bindUniformBuffer(VK_SHADER_STAGE_FRAGMENT_BIT, 0, DxvkBufferSlice());
    });
  }

}
