#include "d3d11_context_imm.h"
#include "d3d11_context_def.h"

namespace dxvk {

  D3D11ShadingRateView::D3D11ShadingRateView(D3D11Device* device, ID3D11Resource* resource,
    const Rc<DxvkImageView>& imageView)
  : D3D11DeviceChild<ID3D11VkExtVrsView>(device), m_resource(resource), m_imageView(imageView) {
    ResourceAddRefPrivate(m_resource);
  }

  D3D11ShadingRateView::~D3D11ShadingRateView() {
    ResourceReleasePrivate(m_resource);
  }

  HRESULT STDMETHODCALLTYPE D3D11ShadingRateView::QueryInterface(REFIID riid, void** object) {
    if (!object)
      return E_POINTER;
    *object = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(ID3D11DeviceChild)
     || riid == __uuidof(ID3D11View) || riid == __uuidof(ID3D11VkExtVrsView)) {
      *object = ref(this);
      return S_OK;
    }
    return E_NOINTERFACE;
  }

  void STDMETHODCALLTYPE D3D11ShadingRateView::GetResource(ID3D11Resource** resource) {
    if (resource)
      *resource = ref(m_resource);
  }

  template<typename ContextType>
  ULONG STDMETHODCALLTYPE D3D11DeviceContextVrs<ContextType>::AddRef() {
    return m_ctx->AddRef();
  }

  template<typename ContextType>
  ULONG STDMETHODCALLTYPE D3D11DeviceContextVrs<ContextType>::Release() {
    return m_ctx->Release();
  }

  template<typename ContextType>
  HRESULT STDMETHODCALLTYPE D3D11DeviceContextVrs<ContextType>::QueryInterface(REFIID riid, void** object) {
    return m_ctx->QueryInterface(riid, object);
  }

  template<typename ContextType>
  BOOL STDMETHODCALLTYPE D3D11DeviceContextVrs<ContextType>::SupportsShadingRateImage() {
    return m_ctx->m_device->canUseShadingRateImage();
  }

  template<typename ContextType>
  HRESULT STDMETHODCALLTYPE D3D11DeviceContextVrs<ContextType>::CreateShadingRateView(
          ID3D11Resource* resource,
    const D3D11_SHADER_RESOURCE_VIEW_DESC* desc,
          IUnknown** view) {
    if (!resource || !desc || !view)
      return E_INVALIDARG;
    *view = nullptr;
    if (!SupportsShadingRateImage())
      return DXGI_ERROR_UNSUPPORTED;
    Com<ID3D11Device> owner;
    resource->GetDevice(&owner);
    if (owner.ptr() != static_cast<ID3D11Device*>(m_ctx->m_parent))
      return E_INVALIDARG;
    D3D11_RESOURCE_DIMENSION dimension;
    resource->GetType(&dimension);
    if (dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D
     || (desc->Format != DXGI_FORMAT_R8_UINT && desc->Format != DXGI_FORMAT_R8_TYPELESS))
      return E_INVALIDARG;
    auto texture = GetCommonTexture(resource);
    auto resourceDesc = texture->Desc();
    if ((resourceDesc->Format != DXGI_FORMAT_R8_UINT && resourceDesc->Format != DXGI_FORMAT_R8_TYPELESS)
     || resourceDesc->SampleDesc.Count != 1 || resourceDesc->Usage == D3D11_USAGE_STAGING)
      return E_INVALIDARG;
    if (resourceDesc->MiscFlags & (D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX
       | D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_TILED))
      return DXGI_ERROR_UNSUPPORTED;
    UINT mip, firstLayer = 0, layers = 1;
    bool arrayView = desc->ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    if (arrayView) {
      mip = desc->Texture2DArray.MostDetailedMip;
      firstLayer = desc->Texture2DArray.FirstArraySlice;
      layers = desc->Texture2DArray.ArraySize;
      if (desc->Texture2DArray.MipLevels != 1)
        return E_INVALIDARG;
    } else if (desc->ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D) {
      mip = desc->Texture2D.MostDetailedMip;
      if (desc->Texture2D.MipLevels != 1 || resourceDesc->ArraySize != 1)
        return E_INVALIDARG;
    } else {
      return E_INVALIDARG;
    }
    if (mip >= resourceDesc->MipLevels || !layers || firstLayer >= resourceDesc->ArraySize
     || layers > resourceDesc->ArraySize - firstLayer)
      return E_INVALIDARG;
    auto image = texture->GetImage();
    if (!image)
      return E_INVALIDARG;
    if (image->info().shared || !image->canRelocate())
      return DXGI_ERROR_UNSUPPORTED;
    DxvkFormatQuery query = { };
    query.format = image->info().format;
    query.type = image->info().type;
    query.tiling = image->info().tiling;
    query.usage = image->info().usage | VK_IMAGE_USAGE_SHADING_RATE_IMAGE_BIT_NV;
    query.flags = image->info().flags | VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
    auto limits = m_ctx->m_device->getFormatLimits(query);
    if (!limits || !(limits->sampleCounts & image->info().sampleCount)
     || image->info().extent.width > limits->maxExtent.width
     || image->info().extent.height > limits->maxExtent.height
     || image->info().mipLevels > limits->maxMipLevels
     || image->info().numLayers > limits->maxArrayLayers)
      return DXGI_ERROR_UNSUPPORTED;
    try {
      DxvkImageViewKey key;
      key.viewType = arrayView ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
      key.usage = VK_IMAGE_USAGE_SHADING_RATE_IMAGE_BIT_NV;
      key.format = VK_FORMAT_R8_UINT;
      key.layout = VK_IMAGE_LAYOUT_GENERAL;
      key.aspects = VK_IMAGE_ASPECT_COLOR_BIT;
      key.mipIndex = mip;
      key.mipCount = 1;
      key.layerIndex = firstLayer;
      key.layerCount = layers;
      *view = ref(new D3D11ShadingRateView(m_ctx->m_parent, resource, image->createView(key)));
      return S_OK;
    } catch (const DxvkError& error) {
      Logger::err(error.message());
      return E_FAIL;
    }
  }

  template<typename ContextType>
  HRESULT STDMETHODCALLTYPE D3D11DeviceContextVrs<ContextType>::SetShadingRateView(IUnknown* view) {
    if (!SupportsShadingRateImage())
      return DXGI_ERROR_UNSUPPORTED;
    Com<ID3D11VkExtVrsView> internal;
    Rc<DxvkImageView> imageView;
    if (view) {
      if (FAILED(view->QueryInterface(IID_PPV_ARGS(&internal))))
        return E_INVALIDARG;
      auto native = static_cast<D3D11ShadingRateView*>(internal.ptr());
      if (native->device() != m_ctx->m_parent)
        return E_INVALIDARG;
      imageView = native->imageView();
      if (!imageView->image()->canRelocate()
       && !(imageView->image()->info().usage & VK_IMAGE_USAGE_SHADING_RATE_IMAGE_BIT_NV))
        return DXGI_ERROR_UNSUPPORTED;
    }
    auto lock = m_ctx->LockContext();
    m_ctx->m_state.vrs.view = internal ? static_cast<D3D11ShadingRateView*>(internal.ptr()) : nullptr;
    m_ctx->m_state.vrs.image = imageView;
    m_ctx->EmitCs([cView = std::move(imageView), cState = m_ctx->m_state.vrs.state] (DxvkContext* ctx) {
      ctx->setShadingRateImage(cView, cState);
    });
    return S_OK;
  }

  template<typename ContextType>
  HRESULT STDMETHODCALLTYPE D3D11DeviceContextVrs<ContextType>::SetViewportShadingRates(
          UINT count,
    const D3D11_VK_VIEWPORT_SHADING_RATE* rates) {
    if (count > 16 || (count && !rates))
      return E_INVALIDARG;
    if (!SupportsShadingRateImage())
      return DXGI_ERROR_UNSUPPORTED;
    DxvkShadingRateState state;
    for (UINT viewport = 0; viewport < count; viewport++) {
      if (rates[viewport].Version != 1)
        return E_INVALIDARG;
      if (rates[viewport].Enable) {
        state.enabled = true;
        for (UINT entry = 0; entry < 16; entry++) {
          if (rates[viewport].Rates[entry] > 11)
            return E_INVALIDARG;
          state.palettes[viewport][entry] = VkShadingRatePaletteEntryNV(rates[viewport].Rates[entry]);
        }
      }
    }
    auto lock = m_ctx->LockContext();
    m_ctx->m_state.vrs.state = state;
    m_ctx->EmitCs([cView = m_ctx->m_state.vrs.image, cState = state] (DxvkContext* ctx) {
      ctx->setShadingRateImage(cView, cState);
    });
    return S_OK;
  }

  template class D3D11DeviceContextVrs<D3D11DeferredContext>;
  template class D3D11DeviceContextVrs<D3D11ImmediateContext>;

}
