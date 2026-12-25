// Build with x86_64-w64-mingw32-g++ -static clear-3d.cpp -ld3d11 -o clear-3d.exe
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

using Microsoft::WRL::ComPtr;

static void check(HRESULT hr) {
  if (FAILED(hr)) {
    std::fprintf(stderr, "D3D11 error %#lx\n", hr);
    std::exit(1);
  }
}

int main() {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
    D3D11_SDK_VERSION, &device, nullptr, &context));

  struct Range {
    UINT mip, first, count;
  };

  const Range ranges[] = {
    { 0, 0, ~0u }, { 0, 0, 13 }, { 0, 0, 3 }, { 0, 3, 5 }, { 0, 12, 1 },
    { 1, 1, 2 }, { 1, 2, ~0u }, { 2, 1, 1 },
  };

  constexpr UINT sentinel = 0x3f000000;
  UINT failures = 0;

  for (auto format : { DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32_FLOAT }) {
    D3D11_TEXTURE3D_DESC desc = { 37, 19, 13, 3, format,
      D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, 0 };

    ComPtr<ID3D11Texture3D> image, readback;
    check(device->CreateTexture3D(&desc, nullptr, &image));
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.BindFlags = 0;
    check(device->CreateTexture3D(&desc, nullptr, &readback));

    std::vector<UINT> data(desc.Width * desc.Height * desc.Depth, sentinel);
    for (auto range : ranges) {
      for (UINT mip = 0; mip < desc.MipLevels; mip++) {
        UINT pitch = (desc.Width >> mip) * sizeof(UINT);
        context->UpdateSubresource(image.Get(), mip, nullptr, data.data(), pitch, pitch * (desc.Height >> mip));
      }

      D3D11_UNORDERED_ACCESS_VIEW_DESC view = { };
      view.Format = format;
      view.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE3D;
      view.Texture3D = { range.mip, range.first, range.count };

      ComPtr<ID3D11UnorderedAccessView> uav;
      bool defaultView = !range.mip && !range.first && range.count == ~0u;
      check(device->CreateUnorderedAccessView(image.Get(), defaultView ? nullptr : &view, &uav));

      const UINT uintValue[4] = { 42 };
      const FLOAT floatValue[4] = { 1.0f };
      if (format == DXGI_FORMAT_R32_UINT)
        context->ClearUnorderedAccessViewUint(uav.Get(), uintValue);
      else
        context->ClearUnorderedAccessViewFloat(uav.Get(), floatValue);

      context->CopyResource(readback.Get(), image.Get());
      for (UINT mip = 0; mip < desc.MipLevels; mip++) {
        D3D11_MAPPED_SUBRESOURCE map;
        check(context->Map(readback.Get(), mip, D3D11_MAP_READ, 0, &map));
        for (UINT z = 0; z < (desc.Depth >> mip); z++) {
          bool cleared = mip == range.mip && z >= range.first && z - range.first < range.count;
          UINT expected = cleared ? (format == DXGI_FORMAT_R32_UINT ? 42u : 0x3f800000u) : sentinel;
          for (UINT y = 0; y < (desc.Height >> mip); y++) {
            auto row = reinterpret_cast<const UINT*>(static_cast<const BYTE*>(map.pData)
              + z * map.DepthPitch + y * map.RowPitch);
            if (!std::all_of(row, row + (desc.Width >> mip), [=] (UINT v) { return v == expected; })) {
              std::fprintf(stderr, "Format %u, clear {%u,%u,%u}, wrong mip %u slice %u row %u\n",
                unsigned(format), range.mip, range.first, range.count, mip, z, y);
              failures++;
              break;
            }
          }
        }
        context->Unmap(readback.Get(), mip);
      }
    }
  }

  std::printf("3D UAV clear failures: %u\n", failures);
  return failures ? 1 : 0;
}
