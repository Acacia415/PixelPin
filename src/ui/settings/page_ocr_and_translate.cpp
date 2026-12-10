#include "ui/settings/settings_dialog_shell.hpp"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/overlay/overlay_translate_layer.hpp"

namespace pixelpin::ui {

void SettingsDialogShell::buildPageOcrAndTranslate() {
    auto* page = addNavigationPage(QStringLiteral("文字识别与翻译"));

    auto* ocrCard = addSectionCard(page, QStringLiteral("离线 ONNX 文字识别 (OCR)"));
    bindStrCombo(ocrCard, "ocr_language", QStringLiteral("默认识别语言"), data_.ocr_language,
                 {{QStringLiteral("跟随软件语言"), "follow_software"},
                  {QStringLiteral("简体中文 / 英文混合"), "zh-Hans"},
                  {QStringLiteral("English"), "en"},
                  {QStringLiteral("日本語"), "ja"}});
    bindIntCombo(ocrCard, "ocr_layout", QStringLiteral("默认段落排版"), data_.ocr_layout,
                 {{QStringLiteral("智能分段"), 0}, {QStringLiteral("合并换行"), 1}, {QStringLiteral("保留原始换行"), 2}});
    bindIntCombo(ocrCard, "ocr_punctuation", QStringLiteral("标点符号规整"), data_.ocr_punctuation,
                 {{QStringLiteral("保持原样"), 0}, {QStringLiteral("统一半角英文标点"), 1}, {QStringLiteral("统一全角中文标点"), 2}});
    bindInt(ocrCard, "ocr_confirmation", QStringLiteral("弹出分栏确认窗场景掩码"), data_.ocr_confirmation, 0, 15);
    bindBool(ocrCard, "ocr_remove_spaces", QStringLiteral("自动移除识别文本中的多余空格"), data_.ocr_remove_spaces);

    auto* trCard = addSectionCard(page, QStringLiteral("截图原地流式翻译与多后端服务"));
    bindStrCombo(trCard, "translate_provider", QStringLiteral("翻译服务提供商"), data_.translate_provider,
                 {{QStringLiteral("本地 Ollama 模型"), "local"},
                  {QStringLiteral("OpenAI 兼容流式 API"), "openai"},
                  {QStringLiteral("有道图片翻译 v3"), "youdao"},
                  {QStringLiteral("百度图片翻译 API"), "baidu"}});
    bindStrCombo(trCard, "translate_source_lang", QStringLiteral("源语言"), data_.translate_source_lang,
                 {{QStringLiteral("自动检测"), "auto"}, {QStringLiteral("English"), "en"},
                  {QStringLiteral("日本語"), "ja"}, {QStringLiteral("简体中文"), "zh-CHS"}});
    bindStrCombo(trCard, "translate_target_lang", QStringLiteral("目标语言"), data_.translate_target_lang,
                 {{QStringLiteral("简体中文"), "zh-CHS"}, {QStringLiteral("English"), "en"}, {QStringLiteral("日本語"), "ja"}});
    bindStrCombo(trCard, "translate_fallback_lang", QStringLiteral("同语种自动回退目标语言"), data_.translate_fallback_lang,
                 {{QStringLiteral("English"), "en"}, {QStringLiteral("简体中文"), "zh-CHS"}});
    bindBool(trCard, "translate_enable_fallback", QStringLiteral("当源语言与目标语言相同时自动译为回退语言"), data_.translate_enable_fallback);
    bindInt(trCard, "translate_mode", QStringLiteral("译文合成精细度档位"), data_.translate_mode, 0, 3);
    bindStrCombo(trCard, "translate_display_mode", QStringLiteral("译文呈现方式"), data_.translate_display_mode,
                 {{QStringLiteral("截图中原地覆盖回填 (推荐)"), "overlay"}, {QStringLiteral("双语对照图像"), "bilingual"}});
    bindBool(trCard, "translate_topmost", QStringLiteral("翻译视图保持置顶"), data_.translate_topmost);

    auto* aiCard = addSectionCard(page, QStringLiteral("Ollama / OpenAI / 有道 / 百度 凭据与预设"));
    bindString(aiCard, "local_model", QStringLiteral("本地 Ollama 模型名"), data_.local_model);
    auto* presetCombo = bindStrCombo(
        aiCard, "ai_api_preset", QStringLiteral("云端 AI 接口预设"), data_.ai_api_preset,
        {{QStringLiteral("OpenAI 官方"), "openai"},
         {QStringLiteral("DeepSeek"), "deepseek"},
         {QStringLiteral("Gemini OpenAI 兼容"), "gemini"},
         {QStringLiteral("自定义端点"), "custom"}});
    auto* baseUrlEdit = bindString(aiCard, "ai_api_base_url", QStringLiteral("AI API Base URL"), data_.ai_api_base_url);
    bindString(aiCard, "ai_api_key", QStringLiteral("AI API Key"), data_.ai_api_key, true);
    bindString(aiCard, "ai_model", QStringLiteral("AI 模型名称"), data_.ai_model);
    bindBool(aiCard, "ai_use_vision", QStringLiteral("启用多模态视觉模型直译图像"), data_.ai_use_vision);

    connect(presetCombo, &QComboBox::currentIndexChanged, this, [this, presetCombo, baseUrlEdit](int idx) {
        if (loadingUi_ || idx < 0) return;
        const QString p = presetCombo->itemData(idx).toString();
        if (p == QStringLiteral("openai")) baseUrlEdit->setText(QStringLiteral("https://api.openai.com/v1"));
        else if (p == QStringLiteral("deepseek")) baseUrlEdit->setText(QStringLiteral("https://api.deepseek.com/v1"));
        else if (p == QStringLiteral("gemini")) baseUrlEdit->setText(QStringLiteral("https://generativelanguage.googleapis.com/v1beta/openai"));
    });

    bindBool(aiCard, "youdao_use_custom_key", QStringLiteral("使用自定义有道智云密钥"), data_.youdao_use_custom_key);
    bindString(aiCard, "youdao_app_key", QStringLiteral("有道 AppKey"), data_.youdao_app_key);
    bindString(aiCard, "youdao_app_secret", QStringLiteral("有道 AppSecret"), data_.youdao_app_secret, true);
    bindString(aiCard, "baidu_app_id", QStringLiteral("百度翻译 AppID"), data_.baidu_app_id);
    bindString(aiCard, "baidu_app_secret", QStringLiteral("百度翻译密钥"), data_.baidu_app_secret, true);

    auto* probeRow = new QWidget();
    auto* probeLayout = new QHBoxLayout(probeRow);
    probeLayout->setContentsMargins(0, 2, 0, 0);
    probeLayout->setSpacing(10);
    probeConnectivityBtn_ = new QPushButton(QStringLiteral("测试翻译连通性"), probeRow);
    probeConnectivityBtn_->setObjectName(QStringLiteral("probeConnectivityButton"));
    connectivityStatusLbl_ = new QLabel(QStringLiteral("未探测"), probeRow);
    connectivityStatusLbl_->setObjectName(QStringLiteral("connectivityStatusLabel"));
    probeLayout->addWidget(probeConnectivityBtn_);
    probeLayout->addWidget(connectivityStatusLbl_, 1);
    connect(probeConnectivityBtn_, &QPushButton::clicked, this, &SettingsDialogShell::probeTranslationConnectivity);
    aiCard->addRow(QStringLiteral("接口诊断"), probeRow);

    page->addStretch(1);
}

contracts::ConnectivityReport SettingsDialogShell::probeTranslationConnectivity() {
    if (!translator_) return {false, 0, 0, "No translator service"};
    contracts::TranslateRequest probe;
    probe.provider = parseTranslateProviderKind(data_.translate_provider);
    probe.sourceLang = data_.translate_source_lang;
    probe.targetLang = data_.translate_target_lang;
    probe.apiBaseUrl = data_.ai_api_base_url;
    probe.apiKey = data_.ai_api_key;
    probe.modelName = (probe.provider == contracts::TranslateProviderKind::LocalOllama) ? data_.local_model : data_.ai_model;
    probe.proxy = parseNetworkProxyConfig(data_.network_proxy);

    const contracts::ConnectivityReport rep = translator_->verifyConnectivity(probe);
    if (connectivityStatusLbl_) {
        if (rep.ok) {
            connectivityStatusLbl_->setStyleSheet(QStringLiteral("color: #15803d; font-weight: 600;"));
            connectivityStatusLbl_->setText(
                QStringLiteral("连通正常 · HTTP %1 · %2 ms").arg(rep.httpStatus).arg(rep.latencyMs));
        } else {
            connectivityStatusLbl_->setStyleSheet(QStringLiteral("color: #dc2626; font-weight: 600;"));
            connectivityStatusLbl_->setText(
                QStringLiteral("连通失败 (%1): %2").arg(rep.httpStatus).arg(QString::fromStdString(rep.message)));
        }
    }
    return rep;
}

}  // namespace pixelpin::ui
