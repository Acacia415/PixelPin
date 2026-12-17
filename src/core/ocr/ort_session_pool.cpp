#include "ocr_internal.hpp"
#include "ocr_language_packs.hpp"
#include "windows_ocr.hpp"

#include <algorithm>

#include <chrono>
#include <exception>
#include <mutex>
#include <stdexcept>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QStringList>
#include <QTimer>

#include "../config/settings_internal.hpp"
#include "swooframe/contracts/core_factories.hpp"

#ifdef SWOOFRAME_WITH_ORT
#include <onnxruntime_cxx_api.h>
#endif

namespace swooframe::core::ocr {
namespace {

#ifdef SWOOFRAME_WITH_ORT
struct ModelFile {
    const char* name;
    qsizetype bytes;
    const char* sha256;
};

constexpr ModelFile files[]{
    {"PP-OCRv6_det_small.onnx", 9929594, "090f04abcd9d9a7498bc4ebf677e4cb9bdce1fe4197ddb7e529f1ef44e1ff94f"},
    {"PP-OCRv6_rec_small.onnx", 21234383, "6f327246b50388f3c176ae304bd95767ea6dc0c9ae92153ef8cbe210b3c14884"},
    {"ch_ppocr_mobile_v2.0_cls_mobile.onnx", 585532, "e47acedf663230f8863ff1ab0e64dd2d82b838fceb5957146dab185a89d6215c"},
};

config::Path modelRoot();

void initializeRuntime() {
    static std::once_flag initialized;
    std::call_once(initialized, [] {
#ifdef _WIN32
        const auto policy = config::resolveStoragePolicy();
        const auto override = qEnvironmentVariable("SWOOFRAME_ORT_LIBRARY").trimmed();
        const auto binary = QStringLiteral("onnxruntime.dll");
        const auto path = config::nativePath(binary);
        const auto localRuntime = config::Path("onnxruntime") / "lib" / path;
        const auto candidates = override.isEmpty() ?
            std::vector<config::Path>{policy.executableDir / path, policy.executableDir / "runtime" / localRuntime,
                                      modelRoot().parent_path() / localRuntime} :
            std::vector<config::Path>{config::nativePath(override)};
        QString selected;
        for (const auto& candidate : candidates) {
            const auto allowed = config::permittedPath(policy, candidate, true);
            if (!allowed.empty() && QFile::exists(config::fileName(allowed))) {
                selected = config::fileName(allowed);
                break;
            }
        }
        if (selected.isEmpty()) throw std::runtime_error("ONNX Runtime CPU library is unavailable");
        QLibrary library(selected);
#else
        QLibrary library("onnxruntime");
#endif
        library.setLoadHints(QLibrary::PreventUnloadHint);
        const auto getApiBase = reinterpret_cast<decltype(&OrtGetApiBase)>(library.resolve("OrtGetApiBase"));
        if (!getApiBase) throw std::runtime_error("ONNX Runtime CPU library is unavailable");
        const auto* api = getApiBase()->GetApi(ORT_API_VERSION);
        if (!api) throw std::runtime_error("ONNX Runtime API version is incompatible");
        Ort::InitApi(api);
    });
}

config::Path modelRoot() {
    const auto explicitPath = qEnvironmentVariable("SWOOFRAME_OCR_MODEL_DIR").trimmed();
    if (!explicitPath.isEmpty()) return config::nativePath(explicitPath);
    const auto base = config::nativePath(QCoreApplication::applicationDirPath());
    const auto bundled = base / "models";
    if (QFile::exists(config::fileName(bundled / files[0].name))) return bundled;
    const auto developerModels = config::nativePath(QDir::current().filePath("runtime/models"));
    if (qEnvironmentVariableIsSet("SWOOFRAME_ENFORCE_DRIVE") &&
        QFile::exists(config::fileName(developerModels / files[0].name))) return developerModels;
    return base / "runtime" / "models";
}

QByteArray checkedWeights(const config::StoragePolicyInfo& policy, const config::Path& root,
                          const ModelFile& expected) {
    const auto path = config::permittedPath(policy, root / expected.name, true);
    QFile file(config::fileName(path));
    if (path.empty() || !file.open(QIODevice::ReadOnly) || file.size() != expected.bytes)
        throw std::runtime_error(std::string("Missing or incomplete OCR model: ") + expected.name);
    const auto weights = file.read(expected.bytes + 1);
    if (weights.size() != expected.bytes ||
        QCryptographicHash::hash(weights, QCryptographicHash::Sha256).toHex() != expected.sha256)
        throw std::runtime_error(std::string("OCR model hash mismatch: ") + expected.name);
    return weights;
}

QByteArray localWeights(const config::StoragePolicyInfo& policy, const config::Path& path) {
    constexpr qint64 limit = 128 * 1024 * 1024;
    const auto allowed = config::permittedPath(policy, path, true);
    QFile file(config::fileName(allowed));
    if (allowed.empty() || !file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > limit)
        throw std::runtime_error("The local OCR recognition model is missing or unreadable");
    const auto expected = file.size();
    const auto weights = file.read(expected + 1);
    if (weights.size() != expected) throw std::runtime_error("The local OCR recognition model changed while reading");
    return weights;
}

struct Network {
    Ort::Session session;
    std::string inputName;
    std::string outputName;

    Network(Ort::Env& env, const Ort::SessionOptions& options, const QByteArray& weights)
        : session(env, weights.constData(), static_cast<std::size_t>(weights.size()), options) {
        if (session.GetInputCount() != 1 || session.GetOutputCount() == 0)
            throw std::runtime_error("Unexpected OCR model inputs or outputs");
        Ort::AllocatorWithDefaultOptions allocator;
        inputName = session.GetInputNameAllocated(0, allocator).get();
        outputName = session.GetOutputNameAllocated(0, allocator).get();
    }
};
#endif

bool automaticLanguage(std::string_view tag) {
    return tag.empty() || tag == "follow_software" || tag == "auto";
}

bool bundledLanguage(std::string_view tag) {
    return tag == "zh-Hans-CN" || tag == "en-US";
}

bool modelFilesPresent(bool includeRecognizer) {
#ifdef SWOOFRAME_WITH_ORT
    const auto policy = config::resolveStoragePolicy();
    const auto root = modelRoot();
    for (const auto& model : files) {
        if (!includeRecognizer && &model == &files[static_cast<int>(Model::Recognition)]) continue;
        const auto path = config::permittedPath(policy, root / model.name, true);
        if (path.empty() || QFileInfo(config::fileName(path)).size() != model.bytes) return false;
    }
    return true;
#else
    Q_UNUSED(includeRecognizer);
    return false;
#endif
}

class OcrEngine final : public IOcrEngine {
public:
    OcrResult recognize(const ImageBuffer& image, const OcrOptions& options, std::stop_token stop) override {
        const auto begin = std::chrono::steady_clock::now();
        OcrResult result;
        try {
            if (stop.stop_requested()) throw std::runtime_error("OCR cancelled");
            if (image.empty()) throw std::runtime_error("OCR requires an image");
            if (options.detectQrCodes) result.qrCodes = scanQrCodes(image, stop);
            if (stop.stop_requested()) throw std::runtime_error("OCR cancelled");
            result.lines = recognizeText(image, options, stop);
            if (stop.stop_requested()) throw std::runtime_error("OCR cancelled");
            assembleText(result, options);
        } catch (const std::exception& error) {
            result.ok = false;
            result.errorMessage = stop.stop_requested() ? "OCR cancelled" : error.what();
            result.lines.clear();
            result.paragraphs.clear();
            result.fullText.clear();
            if (stop.stop_requested()) result.qrCodes.clear();
        }
        result.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - begin).count();
        return result;
    }

    std::vector<QrCodeHit> scanQrCodes(const ImageBuffer& image, std::stop_token stop) override {
        return findQrCodes(image, stop);
    }

    std::vector<OcrLanguageComponent> languageCatalog() const override {
        return makeOcrCatalog(modelFilesPresent(true), modelFilesPresent(false), installedWindowsOcrLanguages());
    }

    void releaseIdleResources() override {
        const std::scoped_lock lock(mutex_);
        models_.reset();
    }

private:
    std::vector<OcrLine> recognizeText(const ImageBuffer& image, const OcrOptions& options, std::stop_token stop) {
        config::Path recognitionWeights;
        const bool followsSoftware = options.language == "follow_software" && !options.applicationLanguage.empty();
        const auto& language = followsSoftware ? options.applicationLanguage : options.language;
        const auto tag = canonicalOcrTag(language);
        const bool automatic = automaticLanguage(tag);
        const bool builtIn = bundledLanguage(tag);
        if (!automatic && (!builtIn || !modelFilesPresent(true))) {
            const auto packs = discoverLocalOcrPacks();
            const auto pack = std::ranges::find_if(packs, [&](const auto& item) { return canonicalOcrTag(item.tag) == tag; });
            if (pack != packs.end()) recognitionWeights = pack->weights;
        }

        std::exception_ptr localError;
        if (automatic || builtIn || !recognitionWeights.empty()) {
            try {
                const auto models = acquire(recognitionWeights);
                if (stop.stop_requested()) throw std::runtime_error("OCR cancelled");
                return models->linesFor(image, stop);
            } catch (const std::exception&) {
                localError = std::current_exception();
            }
        }
        if (stop.stop_requested()) throw std::runtime_error("OCR cancelled");
        if (auto windows = recognizeWithWindows(image, automatic ? std::string_view{} : language, stop)) return std::move(*windows);
        if (followsSoftware) {
            if (auto windows = recognizeWithWindows(image, {}, stop)) return std::move(*windows);
        }
        if (stop.stop_requested()) throw std::runtime_error("OCR cancelled");
        if (localError) std::rethrow_exception(localError);
        throw std::runtime_error("The installed offline models and Windows OCR do not support language: " + std::string(language));
    }

    static std::shared_ptr<const Models> bundledModels() {
        // OCR, translation and the toolbox use the same pinned networks. Keep no global owner.
        static std::mutex mutex;
        static std::weak_ptr<const Models> shared;
        const std::scoped_lock lock(mutex);
#ifdef SWOOFRAME_WITH_ORT
        if (auto existing = shared.lock()) {
            const auto policy = config::resolveStoragePolicy();
            const auto root = modelRoot();
            for (const auto& file : files) checkedWeights(policy, root, file);
            return existing;
        }
#endif
        auto loaded = std::make_shared<Models>();
        shared = loaded;
        return loaded;
    }

    std::shared_ptr<const Models> acquire(const config::Path& recognitionWeights) {
        const QFileInfo info(config::fileName(recognitionWeights));
        const auto mtime = info.lastModified();
        const auto size = info.size();
        const std::scoped_lock lock(mutex_);
        if (!models_ || recognitionWeights != cachedWeights_ || mtime != cachedMtime_ || size != cachedBytes_) {
            models_ = recognitionWeights.empty() ? bundledModels() : std::make_shared<Models>(recognitionWeights);
            cachedWeights_ = recognitionWeights;
            cachedMtime_ = mtime;
            cachedBytes_ = size;
        }
        return models_;
    }

    std::mutex mutex_;
    std::shared_ptr<const Models> models_;
    config::Path cachedWeights_;
    QDateTime cachedMtime_;
    qint64 cachedBytes_ = 0;
};

}  // namespace

struct Models::State {
#ifdef SWOOFRAME_WITH_ORT
    Ort::Env environment{ORT_LOGGING_LEVEL_ERROR, "Swooframe OCR"};
    std::vector<Network> networks;
#endif
    std::vector<std::string> alphabet;
    struct LastImage {
        std::mutex mutex;
        QSize size;
        QByteArray digest;
        std::vector<OcrLine> lines;
        uint64_t revision = 0;
    };
    std::shared_ptr<LastImage> recent = std::make_shared<LastImage>();
};

Models::Models(const std::filesystem::path& recognitionWeights) {
#ifdef SWOOFRAME_WITH_ORT
    initializeRuntime();
    auto state = std::make_unique<State>();
    state->environment.DisableTelemetryEvents();
    Ort::SessionOptions options;
    options.SetIntraOpNumThreads(2);
    options.SetInterOpNumThreads(1);
    options.DisableCpuMemArena();
    options.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
    const auto policy = config::resolveStoragePolicy();
    const auto root = modelRoot();
    state->networks.reserve(std::size(files));
    for (std::size_t i = 0; i < std::size(files); ++i) {
        const auto weights = i == static_cast<std::size_t>(Model::Recognition) && !recognitionWeights.empty()
            ? localWeights(policy, recognitionWeights) : checkedWeights(policy, root, files[i]);
        state->networks.emplace_back(state->environment, options, weights);
    }

    Ort::AllocatorWithDefaultOptions allocator;
    const auto metadata = state->networks[static_cast<int>(Model::Recognition)].session.GetModelMetadata();
    const auto characters = metadata.LookupCustomMetadataMapAllocated("character", allocator);
    if (!characters) throw std::runtime_error("The OCR recognition model has no character dictionary");
    auto symbols = QString::fromUtf8(characters.get()).split(u'\n');
    if (!symbols.empty() && symbols.back().isEmpty()) symbols.removeLast();
    state->alphabet.reserve(static_cast<std::size_t>(symbols.size()) + 2);
    state->alphabet.emplace_back();  // CTC blank.
    for (auto& token : symbols) {
        if (token.endsWith(u'\r')) token.chop(1);
        state->alphabet.push_back(token.toStdString());
    }
    state->alphabet.emplace_back(" ");
    state_ = std::move(state);
#else
    throw std::runtime_error("This build has no ONNX Runtime SDK");
#endif
}

Models::~Models() = default;

std::vector<OcrLine> Models::linesFor(const ImageBuffer& image, std::stop_token stop) const {
    // A pin and the text window can submit the same pixels back to back. Reuse only
    // raw detections from this model instance. Formatting and QR scans stay per request.
    auto* app = QCoreApplication::instance();
    if (!app || QCoreApplication::closingDown()) return recognizeLines(image, *this, stop);
    const QSize size(image.width(), image.height());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (int y = 0; y < image.height(); ++y) {
        if (stop.stop_requested()) return {};
        hash.addData(QByteArrayView(image.rowPtr(y), image.width() * 4));
    }
    const auto digest = hash.result();
    const auto& recent = state_->recent;
    {
        const std::scoped_lock lock(recent->mutex);
        if (recent->size == size && recent->digest == digest) return recent->lines;
    }
    auto lines = recognizeLines(image, *this, stop);
    if (stop.stop_requested() || QCoreApplication::closingDown()) return lines;
    uint64_t revision;
    {
        const std::scoped_lock lock(recent->mutex);
        recent->lines = lines;
        recent->digest = digest;
        recent->size = size;
        revision = ++recent->revision;
    }
    QTimer::singleShot(std::chrono::seconds(3), app, [weak = std::weak_ptr(recent), revision] {
        if (const auto entry = weak.lock()) {
            const std::scoped_lock lock(entry->mutex);
            if (entry->revision == revision) {
                entry->digest.clear();
                entry->lines.clear();
            }
        }
    });
    return lines;
}

FloatTensor Models::run(Model model, std::span<float> input, int height, int width, std::stop_token stop) const {
#ifdef SWOOFRAME_WITH_ORT
    if (stop.stop_requested()) throw std::runtime_error("OCR cancelled");
    auto& network = state_->networks[static_cast<std::size_t>(model)];
    const int64_t shape[]{1, 3, height, width};
    const auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    auto tensor = Ort::Value::CreateTensor<float>(memory, input.data(), input.size(), shape, std::size(shape));
    const char* inputName = network.inputName.c_str();
    const char* outputName = network.outputName.c_str();
    Ort::RunOptions options;
    std::stop_callback cancel(stop, [&] {
        auto& api = Ort::GetApi();
        if (auto* status = api.RunOptionsSetTerminate(options)) api.ReleaseStatus(status);
    });
    auto outputs = network.session.Run(options, &inputName, &tensor, 1, &outputName, 1);
    const auto info = outputs.front().GetTensorTypeAndShapeInfo();
    if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
        throw std::runtime_error("Unexpected OCR output tensor type");
    const auto* data = outputs.front().GetTensorData<float>();
    return {info.GetShape(), std::vector<float>(data, data + info.GetElementCount())};
#else
    return {};
#endif
}

const std::vector<std::string>& Models::symbols() const { return state_->alphabet; }

}  // namespace swooframe::core::ocr

namespace swooframe::core {
std::unique_ptr<contracts::IOcrEngine> createOcrEngine() { return std::make_unique<ocr::OcrEngine>(); }
}  // namespace swooframe::core
