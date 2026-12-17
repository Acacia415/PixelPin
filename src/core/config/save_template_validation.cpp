#include "settings_internal.hpp"
#include "common/save_filename_template.hpp"

namespace swooframe::core::config {

bool validSaveTemplate(const QString& text, bool manual, bool recording, const Path& root,
                       const StoragePolicyInfo& policy) {
    const auto rendered = expandSaveTemplate(text, recording ? QStringLiteral("mp4") : QStringLiteral("png"));
    if (rendered.isEmpty()) return false;
    const auto path = nativePath(rendered);
    if (path.filename().empty() || (manual && path.has_parent_path())) return false;
    if (path.has_root_name() && !path.is_absolute()) return false;
    const auto target = permittedPath(policy, path.is_absolute() ? path : root / path);
    if (target.empty()) return false;
    for (const auto& part : target.lexically_normal().relative_path()) {
        if (!isValidSaveFilename(fileName(part))) return false;
    }
    return true;
}

}  // namespace swooframe::core::config
