#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::contracts {

enum class DocumentExportFormat : uint8_t { Xlsx = 0, Docx = 1, Markdown = 2, LaTeX = 3, Pdf = 4 };

struct TableCell { int32_t row = 0, col = 0, rowSpan = 1, colSpan = 1; std::string text; };
struct TableRecognitionResult { bool ok = true; std::string error; int32_t rows = 0, cols = 0; std::vector<TableCell> cells; std::string markdownPreview; };
struct DocumentRecognitionResult { bool ok = true; std::string error, markdown, latex; };
struct FormulaRecognitionResult { bool ok = true; std::string error, latex, mathml, svg; };

class IAiToolboxService {
public:
    virtual ~IAiToolboxService() = default;
    [[nodiscard]] virtual TableRecognitionResult recognizeTable(const ImageBuffer& img, std::stop_token st = {}) = 0;
    [[nodiscard]] virtual DocumentRecognitionResult recognizeDocument(const ImageBuffer& img, std::stop_token st = {}) = 0;
    [[nodiscard]] virtual FormulaRecognitionResult recognizeFormula(const ImageBuffer& img, std::stop_token st = {}) = 0;
    virtual bool exportTableXlsx(const TableRecognitionResult& table, const std::filesystem::path& outPath) const = 0;
    virtual bool exportDocument(const DocumentRecognitionResult& doc, DocumentExportFormat fmt, const std::filesystem::path& outPath) const = 0;
};

struct PinArchiveThumbnail {
    std::array<double, 4> sourceRect{};
    int32_t width = 60, height = 60;
    double normalScale = 1.0;
    std::optional<PixelPoint> normalPosition;
    bool moved = false;
};

struct PinArchiveItem {
    std::string id, groupId = "default", title;
    PixelRect screenBounds;
    double scale = 1.0;
    int32_t opacityPercent = 100, rotationDeg = 0;
    bool topmost = true, thumbnailCollapsed = false;
    int64_t createdAtEpochMs = 0;
    ImageBuffer image;
    bool hidden = false;
    std::optional<int64_t> closedAtEpochNs;
    std::optional<PixelPoint> windowPosition;
    double devicePixelRatio = 1.0;
    bool locked = false;
    std::optional<bool> textSelectable;
    std::optional<PinArchiveThumbnail> thumbnail;
    ImageBuffer displayImage;
    bool imageTransformed = false, flipHorizontal = false, flipVertical = false;
};

struct PinGroup { std::string id = "default", name = "默认"; bool active = true; int64_t updatedAtEpochMs = 0; };

struct ScreenshotHistoryEntry {
    std::string key, imageFile;
    // Both rectangles use the virtual desktop origin at the time of capture.
    PixelRect selection, frameBounds;
};

class IPinArchiveStore {
public:
    virtual ~IPinArchiveStore() = default;
    [[nodiscard]] virtual std::vector<PinGroup> listGroups() const = 0;
    virtual bool upsertGroup(const PinGroup& group) = 0;
    virtual bool deleteGroup(const std::string& groupId, std::optional<std::string> moveTo = std::nullopt) = 0;
    virtual bool clearGroup(const std::string& groupId) = 0;
    virtual bool assignPinToGroup(const std::string& pinId, const std::string& groupId) = 0;
    virtual std::string savePin(const PinArchiveItem& item, int32_t maxClosedHistory = 99999) = 0;
    [[nodiscard]] virtual std::vector<PinArchiveItem> loadGroupPins(const std::string& groupId, bool includeClosed = true) const = 0;
    virtual bool removePin(const std::string& pinId) = 0;
    virtual bool discardClosedPin(const std::string& pinId, int64_t closedAtEpochNs) = 0;
    virtual int32_t pruneInvalidClosedPins() = 0;
    virtual void trimClosedPins(int32_t limit) = 0;
    [[nodiscard]] virtual bool hasClosedPins() const = 0;
    virtual void recordCaptureArea(const PixelRect& area, int32_t maxHistory = 100) = 0;
    [[nodiscard]] virtual std::vector<PixelRect> recentCaptureAreas() const = 0;
    virtual void trimCaptureAreas(int32_t limit) = 0;
    virtual bool recordScreenshot(const ImageBuffer& frame, PixelRect frameBounds, PixelRect selection,
                                  PixelPoint desktopOrigin, int32_t maxHistory) = 0;
    [[nodiscard]] virtual std::vector<ScreenshotHistoryEntry> listScreenshots(int32_t limit = 99999) const = 0;
    [[nodiscard]] virtual ImageBuffer readScreenshotFrame(const ScreenshotHistoryEntry& entry) const = 0;
    virtual bool removeScreenshot(const std::string& key) = 0;
    virtual void trimScreenshots(int32_t limit) = 0;
};

class ISystemIntegration {
public:
    virtual ~ISystemIntegration() = default;
    [[nodiscard]] virtual bool isAutorunEnabled() const = 0;
    virtual bool setAutorunEnabled(bool enabled, const std::filesystem::path& exePath = {}) = 0;
    virtual bool syncInstallerAutorun(const std::filesystem::path& exePath = {}) = 0;
    [[nodiscard]] virtual int explorerContextMenuMode() const = 0;
    virtual bool setExplorerContextMenuMode(int mode, const std::filesystem::path& exePath = {}) = 0;
    [[nodiscard]] virtual bool isRunningAsAdmin() const = 0;
    virtual bool requestRestartAsAdmin(std::span<const std::string> args = {}) = 0;
};

struct ReleaseInfo {
    bool updateAvailable = false;
    std::string currentVersion, latestVersion, releaseNotes, assetUrl, expectedSha256;
    uint64_t assetSizeBytes = 0;
};

struct UpdateProgress { uint64_t downloadedBytes = 0, totalBytes = 0; bool sha256Verified = false; std::string statusText; };

class IUpdateCoordinator {
public:
    using ProgressCallback = std::function<void(const UpdateProgress&)>;
    virtual ~IUpdateCoordinator() = default;
    [[nodiscard]] virtual ReleaseInfo checkForUpdates(const std::string& currentVersion, bool includePrerelease = false, std::stop_token st = {}) = 0;
    virtual bool downloadAndVerify(const ReleaseInfo& release, const std::filesystem::path& destFile, ProgressCallback onProgress = {}, std::stop_token st = {}) = 0;
    virtual bool stageTransactionalUpdate(const std::filesystem::path& verifiedPackage) = 0;
    virtual bool rollbackPendingTransactionIfBroken() = 0;
};

}  // namespace swooframe::contracts
