#include "ocr_application_language.hpp"

#include <utility>

#include <QGuiApplication>
#include <QLocale>

namespace swooframe::ui {

std::string ocrApplicationLanguage(std::string_view appLanguage) {
    auto locale = QString::fromUtf8(appLanguage).trimmed().toLower();
    if (locale.isEmpty() || locale == QStringLiteral("auto")) {
        if (qGuiApp && qGuiApp->platformName() == QStringLiteral("offscreen")) return "zh-Hans-CN";
        locale = QLocale::system().bcp47Name().toLower();
    }
    locale.replace(u'_', u'-');
    if (locale == QStringLiteral("zh-cht") || locale.startsWith(QStringLiteral("zh-hant"))
        || locale == QStringLiteral("zh-tw") || locale == QStringLiteral("zh-hk") || locale == QStringLiteral("zh-mo"))
        return "zh-Hant-TW";
    const auto language = locale.section(u'-', 0, 0);
    static constexpr std::pair<const char*, const char*> preferred[]{
        {"en", "en-US"}, {"ja", "ja-JP"}, {"ko", "ko-KR"}, {"fr", "fr-FR"},
        {"de", "de-DE"}, {"es", "es-ES"}, {"pt", "pt-PT"},
    };
    for (const auto& [prefix, tag] : preferred) if (language == QLatin1StringView(prefix)) return tag;
    return "zh-Hans-CN";
}

}  // namespace swooframe::ui
