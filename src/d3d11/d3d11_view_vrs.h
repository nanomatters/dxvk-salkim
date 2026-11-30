#pragma once

#include "d3d11_device_child.h"
#include "d3d11_vrs_interfaces.h"
#include "../dxvk/dxvk_image.h"

namespace dxvk {

  class D3D11ShadingRateView final : public D3D11DeviceChild<ID3D11VkExtVrsView> {
  public:
    D3D11ShadingRateView(D3D11Device* device, ID3D11Resource* resource,
      const Rc<DxvkImageView>& imageView);
    ~D3D11ShadingRateView();
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
    void STDMETHODCALLTYPE GetResource(ID3D11Resource** resource) override;
    D3D11Device* device() const { return m_parent; }
    const Rc<DxvkImageView>& imageView() const { return m_imageView; }
  private:
    ID3D11Resource* m_resource;
    Rc<DxvkImageView> m_imageView;
  };

}
