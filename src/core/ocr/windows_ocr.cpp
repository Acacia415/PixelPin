#include "windows_ocr.hpp"
#include "ocr_language_packs.hpp"

#ifdef _WIN32
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <thread>

#include <QImage>
#include <QString>

#include <windows.h>
#include <asyncinfo.h>
#include <roapi.h>
#include <robuffer.h>
#include <windows.globalization.h>
#include <windows.graphics.imaging.h>
#include <windows.storage.streams.h>
#include <winstring.h>
#include <wrl/client.h>
#endif

namespace swooframe::core::ocr {
using namespace contracts;
#ifdef _WIN32
namespace {

using Microsoft::WRL::ComPtr;
using ABI::Windows::Foundation::Rect;
using ABI::Windows::Globalization::ILanguage;
using ABI::Windows::Globalization::ILanguageFactory;
using namespace ABI::Windows::Graphics::Imaging;
using ABI::Windows::Storage::Streams::IBuffer;
using ABI::Windows::Storage::Streams::IBufferFactory;
using ::Windows::Storage::Streams::IBufferByteAccess;

// llvm-mingw projects the WinRT types for bitmaps, streams, and language but omits Windows.Media.Ocr.
template<typename Item>
struct VectorView : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 index, Item** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* value) = 0;
};

struct Word : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_BoundingRect(Rect* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* value) = 0;
};

struct Line : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Words(VectorView<Word>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* value) = 0;
};

struct Result : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Lines(VectorView<Line>** value) = 0;
};

struct Operation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(Result** value) = 0;
};

struct Recognizer : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RecognizeAsync(ISoftwareBitmap* image, Operation** value) = 0;
};

struct RecognizerFactory : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MaxImageDimension(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AvailableRecognizerLanguages(VectorView<ILanguage>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsLanguageSupported(ILanguage* language, boolean* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryCreateFromLanguage(ILanguage* language, Recognizer** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryCreateFromUserProfileLanguages(Recognizer** value) = 0;
};

constexpr GUID recognizerFactoryIid{0x5bffa85a, 0x3384, 0x3540, {0x99, 0x40, 0x69, 0x91, 0x20, 0xd4, 0x28, 0xa8}};

class Apartment {
public:
    ~Apartment() { if (SUCCEEDED(status_)) RoUninitialize(); }
    [[nodiscard]] bool available() const { return SUCCEEDED(status_) || status_ == RPC_E_CHANGED_MODE; }
private:
    HRESULT status_ = RoInitialize(RO_INIT_MULTITHREADED);
};

class RuntimeString {
public:
    RuntimeString() = default;
    explicit RuntimeString(std::wstring_view text) {
        WindowsCreateString(text.data(), UINT32(text.size()), &value_);
    }
    ~RuntimeString() { WindowsDeleteString(value_); }
    RuntimeString(const RuntimeString&) = delete;
    RuntimeString& operator=(const RuntimeString&) = delete;
    HSTRING get() const { return value_; }
    HSTRING* address() { return &value_; }
    std::string utf8() const {
        UINT32 length = 0;
        const auto* text = WindowsGetStringRawBuffer(value_, &length);
        return QString::fromWCharArray(text, length).toStdString();
    }
private:
    HSTRING value_ = nullptr;
};

template<typename Interface>
ComPtr<Interface> activation(std::wstring_view name, REFIID iid) {
    RuntimeString className(name);
    ComPtr<Interface> factory;
    RoGetActivationFactory(className.get(), iid, reinterpret_cast<void**>(factory.GetAddressOf()));
    return factory;
}

ComPtr<RecognizerFactory> ocrFactory() {
    return activation<RecognizerFactory>(L"Windows.Media.Ocr.OcrEngine", recognizerFactoryIid);
}

ComPtr<Recognizer> selectRecognizer(RecognizerFactory& factory, std::string_view tag) {
    const auto languageFactory = activation<ILanguageFactory>(L"Windows.Globalization.Language", __uuidof(ILanguageFactory));
    if (!languageFactory.Get()) return {};
    auto create = [&](std::string_view candidate) {
        const RuntimeString languageTag(QString::fromUtf8(candidate).toStdWString());
        ComPtr<ILanguage> language;
        ComPtr<Recognizer> result;
        if (SUCCEEDED(languageFactory->CreateLanguage(languageTag.get(), language.GetAddressOf())) && language.Get())
            factory.TryCreateFromLanguage(language.Get(), result.GetAddressOf());
        return result;
    };
    if (!tag.empty()) {
        auto recognizer = create(tag);
        const auto canonical = canonicalOcrTag(tag);
        return !recognizer.Get() && canonical != tag ? create(canonical) : recognizer;
    }
    for (const auto preferred : {"zh-Hans-CN", "zh-Hant-TW", "en-US"}) {
        if (auto preferredRecognizer = create(preferred); preferredRecognizer.Get()) return preferredRecognizer;
    }
    ComPtr<Recognizer> result;
    factory.TryCreateFromUserProfileLanguages(result.GetAddressOf());
    return result;
}

QImage prepareBitmap(const ImageBuffer& image, UINT32 maxDimension) {
    const QImage rgba(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    auto rgb = rgba.convertToFormat(QImage::Format_RGB32);
    const auto pixels = int64_t(rgb.width()) * rgb.height();
    const double requested = pixels <= 1'600'000 && std::min(rgb.width(), rgb.height()) < 460 ? 2.0 : 1.0;
    const double scale = std::min(requested, double(maxDimension) / std::max(rgb.width(), rgb.height()));
    if (scale == 1.0) return rgb;
    return rgb.scaled(std::max(1, int(rgb.width() * scale)), std::max(1, int(rgb.height() * scale)),
                      Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

ComPtr<ISoftwareBitmap> toSoftwareBitmap(const QImage& image) {
    const auto bufferFactory = activation<IBufferFactory>(L"Windows.Storage.Streams.Buffer", __uuidof(IBufferFactory));
    const auto bitmapFactory = activation<ISoftwareBitmapStatics>(L"Windows.Graphics.Imaging.SoftwareBitmap",
                                                                  __uuidof(ISoftwareBitmapStatics));
    ComPtr<IBuffer> buffer;
    if (image.isNull() || image.sizeInBytes() > UINT32_MAX || !bufferFactory.Get() || !bitmapFactory.Get()) return {};
    const auto length = UINT32(image.sizeInBytes());
    void* access = nullptr;
    // The byte access interface is a separate COM contract implemented by the WinRT Buffer class.
    constexpr GUID byteAccessIid{0x905a0fef, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
    if (FAILED(bufferFactory->Create(length, buffer.GetAddressOf())) || !buffer.Get() ||
        FAILED(buffer->QueryInterface(byteAccessIid, &access))) return {};
    ComPtr<IBufferByteAccess> bytes;
    bytes.Attach(static_cast<IBufferByteAccess*>(access));
    byte* output = nullptr;
    if (FAILED(bytes->Buffer(&output)) || !output || FAILED(buffer->put_Length(length))) return {};
    std::memcpy(output, image.constBits(), length);
    ComPtr<ISoftwareBitmap> bitmap;
    bitmapFactory->CreateCopyWithAlphaFromBuffer(buffer.Get(), BitmapPixelFormat_Bgra8, image.width(), image.height(),
                                                 BitmapAlphaMode_Ignore, bitmap.GetAddressOf());
    return bitmap;
}

ComPtr<Result> waitForResult(Recognizer& engine, ISoftwareBitmap& image, std::stop_token stop) {
    using namespace std::chrono_literals;
    ComPtr<Operation> operation;
    ComPtr<IAsyncInfo> info;
    if (FAILED(engine.RecognizeAsync(&image, operation.GetAddressOf())) || !operation.Get() ||
        FAILED(operation->QueryInterface(__uuidof(IAsyncInfo), reinterpret_cast<void**>(info.GetAddressOf())))) return {};
    const auto deadline = std::chrono::steady_clock::now() + 15s;
    AsyncStatus status;
    while (SUCCEEDED(info->get_Status(&status)) && status == AsyncStatus::Started) {
        if (stop.stop_requested() || std::chrono::steady_clock::now() >= deadline) {
            info->Cancel();
            if (stop.stop_requested()) return {};
            throw std::runtime_error("Windows OCR timed out");
        }
        std::this_thread::sleep_for(10ms);
    }
    ComPtr<Result> result;
    operation->GetResults(result.GetAddressOf());
    info->Close();
    return result;
}

std::array<PixelPoint, 4> corners(PixelRect bounds) {
    return {{{bounds.x, bounds.y}, {bounds.right(), bounds.y}, {bounds.right(), bounds.bottom()},
             {bounds.x, bounds.bottom()}}};
}

struct Mapping {
    double scaleX, scaleY;
    int width, height;
    PixelRect operator()(const Rect& rect) const {
        const int left = int(std::clamp(std::floor(rect.X * scaleX), 0.0, double(width)));
        const int top = int(std::clamp(std::floor(rect.Y * scaleY), 0.0, double(height)));
        const int right = int(std::clamp(std::ceil((rect.X + rect.Width) * scaleX), 0.0, double(width)));
        const int bottom = int(std::clamp(std::ceil((rect.Y + rect.Height) * scaleY), 0.0, double(height)));
        return {left, top, right - left, bottom - top};
    }
};

OcrLine extractLine(Line& source, const Mapping& mapping) {
    OcrLine line;
    RuntimeString text;
    if (SUCCEEDED(source.get_Text(text.address()))) line.text = text.utf8();
    ComPtr<VectorView<Word>> words;
    UINT32 count = 0;
    if (FAILED(source.get_Words(words.GetAddressOf())) || !words.Get() || FAILED(words->get_Size(&count))) return line;
    std::vector<PixelRect> bounds;
    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<Word> word;
        Rect rect{};
        RuntimeString label;
        if (FAILED(words->GetAt(i, word.GetAddressOf())) || !word.Get() || FAILED(word->get_BoundingRect(&rect)) ||
            !std::isfinite(rect.X) || !std::isfinite(rect.Y) || !std::isfinite(rect.X + rect.Width) ||
            !std::isfinite(rect.Y + rect.Height) || FAILED(word->get_Text(label.address()))) continue;
        const auto pixels = mapping(rect);
        if (!pixels.isValid()) continue;
        line.words.push_back({label.utf8(), pixels, corners(pixels)});
        bounds.push_back(pixels);
    }
    line.bounds = PixelRect::unionOf(bounds).value_or(PixelRect{0, 0, 1, 1});
    line.polygon = corners(line.bounds);
    return line;
}

}  // namespace
#endif

std::vector<OcrLanguageComponent> installedWindowsOcrLanguages() {
#ifdef _WIN32
    const Apartment apartment;
    if (!apartment.available()) return {};
    const auto factory = ocrFactory();
    ComPtr<VectorView<ILanguage>> languages;
    UINT32 count = 0;
    if (!factory.Get() || FAILED(factory->get_AvailableRecognizerLanguages(languages.GetAddressOf())) ||
        !languages.Get() || FAILED(languages->get_Size(&count))) return {};
    std::vector<OcrLanguageComponent> result;
    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<ILanguage> language;
        RuntimeString tag, name;
        if (FAILED(languages->GetAt(i, language.GetAddressOf())) || !language.Get() ||
            FAILED(language->get_LanguageTag(tag.address()))) continue;
        language->get_DisplayName(name.address());
        const auto key = tag.utf8();
        const auto title = name.utf8();
        if (!key.empty()) result.push_back({key, title.empty() ? key : title, OcrLanguageSource::WindowsComponent});
    }
    return result;
#else
    return {};
#endif
}

std::optional<std::vector<OcrLine>> recognizeWithWindows(const ImageBuffer& image, std::string_view language,
                                                        std::stop_token stop) {
#ifdef _WIN32
    if (image.empty() || stop.stop_requested()) return {};
    const Apartment apartment;
    if (!apartment.available()) return {};
    const auto factory = ocrFactory();
    UINT32 maxDimension = 0;
    if (!factory.Get() || FAILED(factory->get_MaxImageDimension(&maxDimension)) || !maxDimension) return {};
    const auto engine = selectRecognizer(*factory.Get(), language);
    if (!engine.Get()) return {};
    const auto working = prepareBitmap(image, maxDimension);
    const auto bitmap = toSoftwareBitmap(working);
    if (!bitmap.Get()) throw std::runtime_error("Windows OCR could not prepare the image");
    const auto result = waitForResult(*engine.Get(), *bitmap.Get(), stop);
    if (!result.Get() || stop.stop_requested()) {
        if (stop.stop_requested()) return {};
        throw std::runtime_error("Windows OCR could not recognize the image");
    }
    ComPtr<VectorView<Line>> lines;
    UINT32 count = 0;
    if (FAILED(result->get_Lines(lines.GetAddressOf())) || !lines.Get() || FAILED(lines->get_Size(&count)))
        throw std::runtime_error("Windows OCR returned no line collection");
    const Mapping mapping{double(image.width()) / working.width(), double(image.height()) / working.height(),
                          image.width(), image.height()};
    std::vector<OcrLine> output;
    for (UINT32 i = 0; i < count && !stop.stop_requested(); ++i) {
        ComPtr<Line> line;
        if (SUCCEEDED(lines->GetAt(i, line.GetAddressOf())) && line.Get()) output.push_back(extractLine(*line.Get(), mapping));
    }
    return output;
#else
    (void)image;
    (void)language;
    (void)stop;
    return {};
#endif
}

}  // namespace swooframe::core::ocr
