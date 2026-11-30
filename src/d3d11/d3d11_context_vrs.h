#pragma once

#include "d3d11_vrs_interfaces.h"

namespace dxvk {

  template<typename ContextType>
  class D3D11DeviceContextVrs : public ID3D11VkExtVrsContext {
  public:
    explicit D3D11DeviceContextVrs(ContextType* context) : m_ctx(context) { }
    ULONG STDMETHODCALLTYPE AddRef();
    ULONG STDMETHODCALLTYPE Release();
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object);
    BOOL STDMETHODCALLTYPE SupportsShadingRateImage();
    HRESULT STDMETHODCALLTYPE CreateShadingRateView(ID3D11Resource* resource,
      const D3D11_SHADER_RESOURCE_VIEW_DESC* desc, IUnknown** view);
    HRESULT STDMETHODCALLTYPE SetShadingRateView(IUnknown* view);
    HRESULT STDMETHODCALLTYPE SetViewportShadingRates(UINT count,
      const D3D11_VK_VIEWPORT_SHADING_RATE* rates);
  private:
    ContextType* m_ctx;
  };

}
