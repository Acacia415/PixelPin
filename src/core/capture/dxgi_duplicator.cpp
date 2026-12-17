#include "capture_internal.hpp"

#ifdef _WIN32
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <map>
#endif

namespace swooframe::core::capture {

#ifdef _WIN32
namespace {

using Microsoft::WRL::ComPtr;

struct OutputCapture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIOutputDuplication> duplication;
    ComPtr<ID3D11Texture2D> staging;
    D3D11_TEXTURE2D_DESC texture{};
    DXGI_MODE_ROTATION rotation = DXGI_MODE_ROTATION_IDENTITY;
    PixelRect bounds;
    std::string name;
    bool wideColor = false;
    bool hdr = false;
    float peakNits = 0;
    float whiteNits = 0;
    HdrToneMapFilter filter = HdrToneMapFilter::Raw;
    std::optional<HdrPixelTransform> transform;
};

bool openOutput(OutputCapture& capture, const Display& display) {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf())); ++i) {
        ComPtr<IDXGIOutput> output;
        for (UINT j = 0; SUCCEEDED(adapter->EnumOutputs(j, output.ReleaseAndGetAddressOf())); ++j) {
            DXGI_OUTPUT_DESC desc{};
            if (FAILED(output->GetDesc(&desc)) || !desc.AttachedToDesktop || desc.Monitor != display.monitor)
                continue;
            if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                        &capture.device, nullptr, &capture.context))) return false;

            if (display.wideColor) {
                ComPtr<IDXGIOutput5> advanced;
                const DXGI_FORMAT formats[]{DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R10G10B10A2_UNORM,
                                            DXGI_FORMAT_B8G8R8A8_UNORM};
                if (SUCCEEDED(output.As(&advanced))) {
                    advanced->DuplicateOutput1(capture.device.Get(), 0,
                        static_cast<UINT>(std::size(formats)), formats, &capture.duplication);
                }
            }
            if (!capture.duplication && !display.wideColor) {
                ComPtr<IDXGIOutput1> ordinary;
                if (SUCCEEDED(output.As(&ordinary)))
                    ordinary->DuplicateOutput(capture.device.Get(), &capture.duplication);
            }
            if (!capture.duplication) return false;

            DXGI_OUTDUPL_DESC duplicationDesc{};
            capture.duplication->GetDesc(&duplicationDesc);
            capture.rotation = duplicationDesc.Rotation;
            capture.bounds = display.geometry.physical;
            capture.name = display.geometry.name;
            capture.wideColor = display.wideColor;
            capture.hdr = display.geometry.isHdrActive;
            return true;
        }
    }
    return false;
}

HRESULT acquireFrame(OutputCapture& capture) {
    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    const auto result = capture.duplication->AcquireNextFrame(capture.staging ? 0 : 20, &info, &resource);
    if (result == DXGI_ERROR_WAIT_TIMEOUT && capture.staging) return S_OK;
    if (FAILED(result)) return result;

    struct ReleaseFrame {
        IDXGIOutputDuplication* duplication;
        ~ReleaseFrame() { duplication->ReleaseFrame(); }
    } frame{capture.duplication.Get()};

    // A pointer-only update can be the first successful AcquireNextFrame.
    // Never put its undefined texture in the desktop cache.
    switch (desktopUpdate(capture.staging.Get() != nullptr, info.LastPresentTime.QuadPart)) {
    case DesktopUpdate::Wait: return DXGI_ERROR_WAIT_TIMEOUT;
    case DesktopUpdate::Reuse: return S_OK;
    case DesktopUpdate::Copy: break;
    }
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(resource.As(&texture))) return E_FAIL;
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    if (!capture.staging || desc.Format != capture.texture.Format || desc.Width != capture.texture.Width ||
        desc.Height != capture.texture.Height) {
        desc.BindFlags = 0;
        desc.MiscFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(capture.device->CreateTexture2D(&desc, nullptr, capture.staging.ReleaseAndGetAddressOf())))
            return E_FAIL;
        capture.texture = desc;
    }
    capture.context->CopyResource(capture.staging.Get(), texture.Get());
    return S_OK;
}

PixelPoint sourcePoint(const OutputCapture& capture, int x, int y) {
    const int width = static_cast<int>(capture.texture.Width);
    const int height = static_cast<int>(capture.texture.Height);
    switch (capture.rotation) {
    case DXGI_MODE_ROTATION_ROTATE90: return {y, height - x - 1};
    case DXGI_MODE_ROTATION_ROTATE180: return {width - x - 1, height - y - 1};
    case DXGI_MODE_ROTATION_ROTATE270: return {width - y - 1, x};
    default: return {x, y};
    }
}

ImageBuffer readFrame(OutputCapture& capture, const Display& display, HdrToneMapFilter filter, bool& toneMapped,
                      bool firstFrame) {
    const auto format = capture.texture.Format;
    const bool half = format == DXGI_FORMAT_R16G16B16A16_FLOAT;
    const bool tenBit = format == DXGI_FORMAT_R10G10B10A2_UNORM;
    const bool bgra = format == DXGI_FORMAT_B8G8R8A8_UNORM;
    if (!half && !tenBit && !bgra) return {};
    if (bgra && display.geometry.isHdrActive) return {};
    const auto bounds = display.geometry.physical;
    const bool swapped = capture.rotation == DXGI_MODE_ROTATION_ROTATE90 || capture.rotation == DXGI_MODE_ROTATION_ROTATE270;
    if (capture.texture.Width != static_cast<UINT>(swapped ? bounds.height : bounds.width) ||
        capture.texture.Height != static_cast<UINT>(swapped ? bounds.width : bounds.height)) return {};

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(capture.context->Map(capture.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return {};
    struct UnmapFrame {
        OutputCapture& capture;
        ~UnmapFrame() { capture.context->Unmap(capture.staging.Get(), 0); }
    } frame{capture};

    if (firstFrame && !hasSurfaceData(static_cast<const uint8_t*>(mapped.pData),
            std::size_t(capture.texture.Width) * (half ? 8 : 4), mapped.RowPitch, capture.texture.Height)) return {};

    if ((half || tenBit) && (!capture.transform || capture.filter != filter ||
                            capture.whiteNits != display.geometry.sdrWhiteLevelNits ||
                            capture.peakNits != display.peakNits)) {
        capture.transform.emplace(display, filter);
        capture.whiteNits = display.geometry.sdrWhiteLevelNits;
        capture.peakNits = display.peakNits;
        capture.filter = filter;
    }

    ImageBuffer result(bounds.width, bounds.height);
    const auto* pixels = static_cast<const uint8_t*>(mapped.pData);
    for (int y = 0; y < result.height(); ++y) {
        auto* dst = result.rowPtr(y);
        for (int x = 0; x < result.width(); ++x, dst += 4) {
            const auto src = sourcePoint(capture, x, y);
            const auto* in = pixels + static_cast<std::size_t>(src.y) * mapped.RowPitch + src.x * (half ? 8 : 4);
            if (half) {
                capture.transform->scRgb(reinterpret_cast<const uint16_t*>(in), dst);
            } else if (tenBit) {
                uint32_t packed;
                std::memcpy(&packed, in, sizeof(packed));
                capture.transform->pq(packed, dst);
            } else {
                dst[0] = in[2];
                dst[1] = in[1];
                dst[2] = in[0];
            }
            dst[3] = 255;
        }
    }
    toneMapped = (half || tenBit) && display.geometry.isHdrActive && filter != HdrToneMapFilter::Raw;
    return result;
}

}  // namespace
#endif

struct DesktopDuplicator::State {
#ifdef _WIN32
    std::map<HMONITOR, OutputCapture> outputs;
#endif
};

DesktopDuplicator::DesktopDuplicator() : state_(std::make_unique<State>()) {}
DesktopDuplicator::~DesktopDuplicator() = default;

void DesktopDuplicator::retainDisplays(const std::vector<Display>& displays, CaptureBackendKind preferred, int windowsBuild) {
#ifdef _WIN32
    std::erase_if(state_->outputs, [&](const auto& entry) {
        return std::none_of(displays.begin(), displays.end(), [&](const Display& display) {
            return shouldUseDxgi(preferred, windowsBuild, display.wideColor) &&
                   display.monitor == entry.first && display.geometry.physical == entry.second.bounds &&
                   display.geometry.name == entry.second.name && display.wideColor == entry.second.wideColor &&
                   display.geometry.isHdrActive == entry.second.hdr;
        });
    });
#endif
}

ImageBuffer DesktopDuplicator::capture(const Display& display, HdrToneMapFilter filter, bool& toneMapped) {
#ifdef _WIN32
    const PhysicalDpiContext dpiContext;
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto& output = state_->outputs[display.monitor];
        if (!output.duplication && !openOutput(output, display)) {
            state_->outputs.erase(display.monitor);
            break;
        }
        const bool cold = !output.staging;
        auto status = acquireFrame(output);
        // Match the original bounded cold start. Each acquired surface has
        // already been released before waiting for the next presentation.
        for (int retry = 1; cold && status == DXGI_ERROR_WAIT_TIMEOUT && retry < 16; ++retry) {
            Sleep(10);
            status = acquireFrame(output);
        }
        if (SUCCEEDED(status)) {
            auto image = readFrame(output, display, filter, toneMapped, cold);
            if (!image.empty()) return image;
        }
        if (status == DXGI_ERROR_WAIT_TIMEOUT) break;
        state_->outputs.erase(display.monitor);
        if (status != DXGI_ERROR_ACCESS_LOST && status != DXGI_ERROR_DEVICE_REMOVED &&
            status != DXGI_ERROR_DEVICE_RESET) break;
    }
#endif
    return {};
}

}  // namespace swooframe::core::capture
