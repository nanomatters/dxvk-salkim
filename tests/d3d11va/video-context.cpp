#include <initguid.h>
#include <d3d11_1.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;

static void require(bool ok, const char* what) {
  if (!ok)
    throw std::runtime_error(what);
}

static void check(HRESULT hr, const char* what) {
  if (FAILED(hr))
    std::fprintf(stderr, "%s returned %#lx\n", what, static_cast<unsigned long>(hr));
  require(SUCCEEDED(hr), what);
}

int main() try {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  ComPtr<ID3D11VideoDevice> video;
  ComPtr<ID3D11VideoContext> legacy;
  ComPtr<ID3D11VideoContext1> ctx;
  ComPtr<IUnknown> a, b;
  check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &device, nullptr, &context), "device");
  check(device.As(&video), "video device");
  check(context.As(&ctx), "ID3D11VideoContext1");
  check(ctx.As(&legacy), "ID3D11VideoContext");
  check(legacy.As(&a), "legacy identity");
  check(ctx.As(&b), "context1 identity");
  require(a.Get() == b.Get(), "COM identity mismatch");

  D3D11_VIDEO_PROCESSOR_CONTENT_DESC content = { };
  content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
  content.InputWidth = content.InputHeight = 8;
  content.OutputWidth = content.OutputHeight = 8;
  content.InputFrameRate = content.OutputFrameRate = { 30, 1 };
  ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
  ComPtr<ID3D11VideoProcessor> processor;
  check(video->CreateVideoProcessorEnumerator(&content, &enumerator), "enumerator");
  ComPtr<ID3D11VideoProcessorEnumerator1> enumerator1;
  check(enumerator.As(&enumerator1), "ID3D11VideoProcessorEnumerator1");
  check(enumerator.As(&a), "enumerator identity");
  check(enumerator1.As(&b), "enumerator1 identity");
  require(a.Get() == b.Get(), "enumerator identity mismatch");

  constexpr auto rgb709 = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
  constexpr auto y709 = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
  constexpr auto y2020 = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020;
  constexpr auto pq = DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020;
  constexpr auto target = DXGI_FORMAT_R8G8B8A8_UNORM;
  const auto supports = [&](DXGI_FORMAT src, DXGI_COLOR_SPACE_TYPE in,
                            DXGI_FORMAT dst, DXGI_COLOR_SPACE_TYPE out, BOOL expected) {
    BOOL supported = !expected;
    check(enumerator1->CheckVideoProcessorFormatConversion(src, in, dst, out, &supported), "conversion query");
    require(supported == expected, "wrong conversion support");
  };
  require(enumerator1->CheckVideoProcessorFormatConversion(DXGI_FORMAT_NV12, y709, target, rgb709, nullptr)
          == E_INVALIDARG, "null conversion output");
  UINT flags = 0;
  check(enumerator->CheckVideoProcessorFormat(DXGI_FORMAT_AYUV, &flags), "AYUV format");
  require(flags == D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT, "AYUV must be input only");
  supports(DXGI_FORMAT_NV12, y709, target, rgb709, TRUE);
  supports(DXGI_FORMAT_NV12, y709, DXGI_FORMAT_NV12, y709, TRUE);
  supports(DXGI_FORMAT_NV12, y709, DXGI_FORMAT_NV12, y2020, FALSE);
  supports(DXGI_FORMAT_AYUV, y709, target, rgb709, TRUE);
  supports(DXGI_FORMAT_P010, pq, target, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020, TRUE);
  supports(DXGI_FORMAT_P010, pq, target, rgb709, FALSE);
  supports(DXGI_FORMAT_P010, DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020, target, rgb709, FALSE);
  supports(DXGI_FORMAT_NV12, y2020, target, rgb709, FALSE);
  supports(DXGI_FORMAT_NV12, rgb709, target, rgb709, FALSE);
  supports(DXGI_FORMAT_YUY2, y709, target, rgb709, FALSE);
  supports(DXGI_FORMAT_Y416, y709, target, rgb709, FALSE);
  supports(target, rgb709, DXGI_FORMAT_NV12, y709, FALSE);
  supports(target, rgb709, target, DXGI_COLOR_SPACE_CUSTOM, FALSE);

  check(video->CreateVideoProcessor(enumerator.Get(), 0, &processor), "processor");
  auto vp = processor.Get();
  D3D11_VIDEO_PROCESSOR_CAPS caps = { };
  check(enumerator->GetVideoProcessorCaps(&caps), "caps");
  require(caps.FeatureCaps & D3D11_VIDEO_PROCESSOR_FEATURE_CAPS_MIRROR, "missing mirror capability");

  require(caps.FeatureCaps & D3D11_VIDEO_PROCESSOR_FEATURE_CAPS_SHADER_USAGE, "missing shader usage");
  UINT hints = ~0u;
  D3D11_VIDEO_PROCESSOR_STREAM_BEHAVIOR_HINT hint = { TRUE, 8, 8, DXGI_FORMAT_NV12 };
  check(ctx->VideoProcessorGetBehaviorHints(vp, 8, 8, DXGI_FORMAT_R8G8B8A8_UNORM, 1, &hint, &hints), "hints");
  require(!hints, "unexpected behavior hints");

  DXGI_COLOR_SPACE_TYPE space;
  D3D11_VIDEO_PROCESSOR_COLOR_SPACE old = { };
  ctx->VideoProcessorGetStreamColorSpace1(vp, 0, &space);
  require(space == DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601, "default input");
  ctx->VideoProcessorSetStreamColorSpace1(vp, 0, DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
  legacy->VideoProcessorGetStreamColorSpace(vp, 0, &old);
  require(old.YCbCr_Matrix && old.Nominal_Range == D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235, "709 state");
  old.YCbCr_Matrix = 0;
  legacy->VideoProcessorSetStreamColorSpace(vp, 0, &old);
  ctx->VideoProcessorGetStreamColorSpace1(vp, 0, &space);
  require(space == DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601, "stale input state");
  ctx->VideoProcessorSetOutputColorSpace1(vp, DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709);
  legacy->VideoProcessorGetOutputColorSpace(vp, &old);
  require(old.RGB_Range, "limited output");
  old.RGB_Range = 0;
  legacy->VideoProcessorSetOutputColorSpace(vp, &old);
  ctx->VideoProcessorGetOutputColorSpace1(vp, &space);
  require(space == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, "stale output state");
  BOOL usage = FALSE;
  ctx->VideoProcessorSetOutputShaderUsage(vp, TRUE);
  ctx->VideoProcessorGetOutputShaderUsage(vp, &usage);
  require(usage, "shader usage");

  D3D11_TEXTURE2D_DESC desc = { };
  desc.Width = desc.Height = 8;
  desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  ComPtr<ID3D11Texture2D> dst, stage;
  check(device->CreateTexture2D(&desc, nullptr, &dst), "output");
  desc.BindFlags = 0;
  desc.Usage = D3D11_USAGE_STAGING;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(device->CreateTexture2D(&desc, nullptr, &stage), "staging");
  D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC od = { };
  od.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
  ComPtr<ID3D11VideoProcessorOutputView> output;
  check(video->CreateVideoProcessorOutputView(dst.Get(), enumerator.Get(), &od, &output), "output view");

  const auto input = [&](DXGI_FORMAT format, const void* data, UINT pitch) {
    auto td = desc;
    td.Format = format;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.CPUAccessFlags = 0;
    D3D11_SUBRESOURCE_DATA init = { data, pitch, 0 };
    ComPtr<ID3D11Texture2D> texture;
    check(device->CreateTexture2D(&td, &init, &texture), "input");
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC id = { };
    id.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11VideoProcessorInputView> view;
    check(video->CreateVideoProcessorInputView(texture.Get(), enumerator.Get(), &id, &view), "input view");
    return view;
  };
  const auto blit = [&](ID3D11VideoProcessorInputView* view) {
    D3D11_VIDEO_PROCESSOR_STREAM stream = { };
    stream.Enable = TRUE;
    stream.pInputSurface = view;
    return legacy->VideoProcessorBlt(vp, output.Get(), 0, 1, &stream);
  };
  const auto pixels = [&](UINT size, auto verify) {
    context->CopyResource(stage.Get(), dst.Get());
    D3D11_MAPPED_SUBRESOURCE mapped = { };
    check(context->Map(stage.Get(), 0, D3D11_MAP_READ, 0, &mapped), "readback");
    for (UINT y = 0; y < size; y++)
      for (UINT x = 0; x < size; x++)
        verify(x, y, static_cast<const BYTE*>(mapped.pData) + y * mapped.RowPitch + 4 * x);
    context->Unmap(stage.Get(), 0);
  };

  BYTE rgb[8][8][4] = { };
  for (UINT y = 0; y < 8; y++)
    for (UINT x = 0; x < 8; x++) {
      rgb[y][x][0] = 30 * x;
      rgb[y][x][1] = 30 * y;
      rgb[y][x][3] = 255;
    }
  auto rgba = input(DXGI_FORMAT_R8G8B8A8_UNORM, rgb, 32);
  ctx->VideoProcessorSetStreamColorSpace1(vp, 0, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
  RECT srcRect = { 1, 2, 5, 6 }, dstRect = { 0, 0, 4, 4 };
  ctx->VideoProcessorSetStreamSourceRect(vp, 0, TRUE, &srcRect);
  ctx->VideoProcessorSetStreamDestRect(vp, 0, TRUE, &dstRect);
  for (unsigned i = 0; i < 5; i++) {
    BOOL enabled = i != 4, xFlip = (i & 1) || !enabled, yFlip = (i & 2) || !enabled;
    ctx->VideoProcessorSetStreamMirror(vp, 0, enabled, xFlip, yFlip);
    BOOL e, h, v;
    ctx->VideoProcessorGetStreamMirror(vp, 0, &e, &h, &v);
    require(e == enabled && h == xFlip && v == yFlip, "mirror state");
    check(blit(rgba.Get()), "mirror blit");
    pixels(4, [&](UINT x, UINT y, const BYTE* p) {
      require(p[0] == 30 * (1 + (enabled && xFlip ? 3 - x : x)), "horizontal mirror");
      require(p[1] == 30 * (2 + (enabled && yFlip ? 3 - y : y)), "vertical mirror");
    });
  }
  ctx->VideoProcessorSetStreamSourceRect(vp, 0, FALSE, nullptr);
  ctx->VideoProcessorSetStreamDestRect(vp, 0, FALSE, nullptr);

  // Reference RGB for Y=128, Cb=96, Cr=176.
  BYTE nv12[96];
  std::fill_n(nv12, 64, 128);
  for (UINT i = 64; i < 96; i++)
    nv12[i] = i & 1 ? 176 : 96;
  auto yuv = input(DXGI_FORMAT_NV12, nv12, 8);
  BYTE packed[64][4];
  for (auto& pixel : packed) {
    pixel[0] = 176;
    pixel[1] = 96;
    pixel[2] = 128;
    pixel[3] = 255;
  }
  auto ayuv = input(DXGI_FORMAT_AYUV, packed, 32);
  D3D11_VIDEO_PROCESSOR_STREAM invalid = { };
  invalid.Enable = TRUE;
  require(legacy->VideoProcessorBlt(vp, output.Get(), 0, 1, &invalid) == E_INVALIDARG, "null input");
  std::vector<D3D11_VIDEO_PROCESSOR_STREAM> extra(caps.MaxInputStreams + 1);
  require(legacy->VideoProcessorBlt(vp, output.Get(), 0, UINT(extra.size()), extra.data()) == E_INVALIDARG,
          "invalid stream count");

  const struct {
    DXGI_COLOR_SPACE_TYPE input, output;
    int r, g, b;
  } tests[] = {
    { DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601,    DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, 195, 105, 71 },
    { DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709,    DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, 204, 112, 69 },
    { DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601,  DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, 207, 104, 66 },
    { DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709,  DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, 217, 112, 63 },
    { DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709,  DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709, 202, 112, 70 },
    { DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020, 211, 105, 62 },
  };
  for (auto view : { yuv.Get(), ayuv.Get() }) {
    for (auto& t : tests) {
      ctx->VideoProcessorSetStreamColorSpace1(vp, 0, t.input);
      ctx->VideoProcessorSetOutputColorSpace1(vp, t.output);
      check(blit(view), "YCbCr blit");
      pixels(8, [&](UINT, UINT, const BYTE* p) {
        if (std::abs(p[0] - t.r) > 1 || std::abs(p[1] - t.g) > 1 || std::abs(p[2] - t.b) > 1) {
          std::fprintf(stderr, "Input %u gave %u %u %u\n", UINT(t.input), p[0], p[1], p[2]);
          throw std::runtime_error("colour conversion");
        }
      });
    }
  }

  WORD p010[96];
  for (UINT i = 0; i < 96; i++)
    p010[i] = WORD(nv12[i]) << 8;
  auto yuv10 = input(DXGI_FORMAT_P010, p010, 16);
  // Even when conversion is unadvertised, an unchecked blit should
  // produce a new picture using the source matrix and range.
  const auto bt2020 = [&](ID3D11VideoProcessorInputView* view, DXGI_COLOR_SPACE_TYPE in, DXGI_COLOR_SPACE_TYPE out) {
    ctx->VideoProcessorSetStreamColorSpace1(vp, 0, rgb709);
    ctx->VideoProcessorSetOutputColorSpace1(vp, rgb709);
    check(blit(rgba.Get()), "overwrite previous picture");
    ctx->VideoProcessorSetStreamColorSpace1(vp, 0, in);
    ctx->VideoProcessorSetOutputColorSpace1(vp, out);
    check(blit(view), "BT.2020 blit");
    pixels(8, [](UINT, UINT, const BYTE* p) {
      require(std::abs(p[0] - 211) <= 1 && std::abs(p[1] - 105) <= 1 && std::abs(p[2] - 62) <= 1, "BT.2020 colour");
    });
  };
  bt2020(yuv.Get(), y2020, rgb709);
  bt2020(yuv10.Get(), pq, rgb709);
  bt2020(yuv10.Get(), DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020, rgb709);
  bt2020(yuv10.Get(), DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020, rgb709);
  bt2020(yuv10.Get(), pq, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
  ctx->VideoProcessorSetStreamColorSpace1(vp, 0, DXGI_COLOR_SPACE_CUSTOM);
  require(FAILED(blit(yuv10.Get())), "unknown colour space accepted");

  std::puts("Passed video context, mirroring and colour tests");
  return 0;
} catch (const std::exception& e) {
  std::fprintf(stderr, "%s\n", e.what());
  return 1;
}
