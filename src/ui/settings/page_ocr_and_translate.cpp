#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/overlay/overlay_translate_layer.hpp"
#include "ui/workflows/translation_worker.hpp"

namespace pixelpin::ui {

void SettingsDialogShell::buildTranslation(QVBoxLayout* page) {
    const auto addServiceNote = [](SettingsRows* rows, const QString& text) {
        auto* note = new QLabel(text);
        note->setWordWrap(true);
        note->setStyleSheet(QStringLiteral("color:#888888;font-size:12px;"));
        rows->addRow(note);
    };
    auto* translation = addSectionCard(page, QStringLiteral("翻译"));
    auto* rows = translation;
    auto* provider = bindStrCombo(rows, "translate_provider", QStringLiteral("翻译服务"), data_.translate_provider,
        {{QStringLiteral("有道图片翻译（有道智云）"), "youdao"}, {QStringLiteral("百度图片翻译（百度翻译开放平台）"), "baidu"}, {QStringLiteral("AI 大模型翻译（GPT / DeepSeek 等）"), "ai"}, {QStringLiteral("本地 Ollama（离线免费）"), "local"}});
    bindStrCombo(rows, "translate_source_lang", QStringLiteral("原文语言"), data_.translate_source_lang,
        {{QStringLiteral("自动检测"), "auto"}, {QStringLiteral("简体中文"), "zh-CHS"}, {QStringLiteral("繁体中文"), "zh-CHT"}, {QStringLiteral("英语 (English)"), "en"}, {QStringLiteral("日语 (日本語)"), "ja"}, {QStringLiteral("韩语 (한국어)"), "ko"}, {QStringLiteral("法语 (Français)"), "fr"}, {QStringLiteral("德语 (Deutsch)"), "de"}, {QStringLiteral("西班牙语 (Español)"), "es"}, {QStringLiteral("俄语 (Русский)"), "ru"}});
    bindStrCombo(rows, "translate_target_lang", QStringLiteral("目标语言"), data_.translate_target_lang,
        {{QStringLiteral("简体中文"), "zh-CHS"}, {QStringLiteral("繁体中文"), "zh-CHT"}, {QStringLiteral("英语 (English)"), "en"}, {QStringLiteral("日语 (日本語)"), "ja"}, {QStringLiteral("韩语 (한국어)"), "ko"}, {QStringLiteral("法语 (Français)"), "fr"}, {QStringLiteral("德语 (Deutsch)"), "de"}, {QStringLiteral("西班牙语 (Español)"), "es"}, {QStringLiteral("俄语 (Русский)"), "ru"}});
    bindIntCombo(rows, "translate_mode", QStringLiteral("翻译模式"), data_.translate_mode,
        {{QStringLiteral("图片转文字"), 1}, {QStringLiteral("图片转图片"), 2}});

    auto* fallbackRow = new QWidget();
    fallbackRow->setMaximumWidth(360);
    auto* fallbackLayout = new QHBoxLayout(fallbackRow);
    fallbackLayout->setContentsMargins(0, 0, 0, 0);
    fallbackLayout->setSpacing(8);
    rows = new SettingsRows(fallbackRow);
    auto* enableFallback = bindBool(rows, "translate_enable_fallback", QStringLiteral("启用回退语言"), data_.translate_enable_fallback);
    auto* fallback = bindStrCombo(rows, "translate_fallback_lang", QStringLiteral(""), data_.translate_fallback_lang,
        {{QStringLiteral("简体中文"), "zh-CHS"}, {QStringLiteral("繁体中文"), "zh-CHT"}, {QStringLiteral("英语 (English)"), "en"}, {QStringLiteral("日语 (日本語)"), "ja"}, {QStringLiteral("韩语 (한국어)"), "ko"}, {QStringLiteral("法语 (Français)"), "fr"}, {QStringLiteral("德语 (Deutsch)"), "de"}, {QStringLiteral("西班牙语 (Español)"), "es"}, {QStringLiteral("俄语 (Русский)"), "ru"}});
    fallbackLayout->addWidget(enableFallback);
    fallback->setFixedWidth(156);
    fallbackLayout->addWidget(fallback);
    fallbackLayout->addStretch();
    rows->hide();
    fallback->setEnabled(data_.translate_enable_fallback);
    connect(enableFallback, &QCheckBox::toggled, fallback, &QWidget::setEnabled);
    syncUiCallbacks_.push_back([this, fallback]() { fallback->setEnabled(data_.translate_enable_fallback); });
    translation->addRow(QStringLiteral("同语言时改译为"), fallbackRow);
    rows = translation;
    addServiceNote(rows, QStringLiteral("当源语言与目标语言相同时，自动翻译为回退语言。"));
    auto* vision = bindBool(rows, "ai_use_vision", QStringLiteral("使用支持图像的模型辅助翻译"), data_.ai_use_vision,
                            QStringLiteral("图像翻译"));
    vision->setToolTip(QStringLiteral("关闭时仅发送已识别的文字。开启后，图像也会发送到所选的视觉模型。"));

    auto* local = new SettingsRows(translation);
    rows = local;
    bindString(rows, "local_model", QStringLiteral("本地模型"), data_.local_model);
    addHint(rows, QStringLiteral("需先在本机运行 Ollama，并准备所选模型。"));
    translation->addRow(local);

    auto* youdao = new SettingsRows(translation);
    rows = youdao;
    auto* youdaoCustom = bindBool(rows, "youdao_use_custom_key", QStringLiteral("使用自有智云密钥"), data_.youdao_use_custom_key);
    auto* youdaoKey = bindString(rows, "youdao_app_key", QStringLiteral("APP ID"), data_.youdao_app_key, true);
    auto* youdaoSecret = bindString(rows, "youdao_app_secret", QStringLiteral("Secret Key"), data_.youdao_app_secret, true);
    const auto enableCustomKey = [youdaoCustom](const QString& text) {
        if (!text.trimmed().isEmpty()) youdaoCustom->setChecked(true);
    };
    connect(youdaoKey, &QLineEdit::textEdited, this, enableCustomKey);
    connect(youdaoSecret, &QLineEdit::textEdited, this, enableCustomKey);
    addServiceNote(rows, QStringLiteral("请为有道智云应用开通「图片翻译」并填写 APP ID 与密钥。截图时提交所选图像，连通性测试提交内置小图。"));
    translation->addRow(youdao);

    auto* baidu = new SettingsRows(translation);
    rows = baidu;
    bindString(rows, "baidu_app_id", QStringLiteral("APP ID"), data_.baidu_app_id, true);
    bindString(rows, "baidu_app_secret", QStringLiteral("密钥 (Secret Key)"), data_.baidu_app_secret, true);
    addServiceNote(rows, QStringLiteral("请在百度翻译开放平台开通「图片翻译」并填写 APP ID 与密钥。截图时提交所选图像，连通性测试提交内置小图。"));
    translation->addRow(baidu);

    auto* ai = new SettingsRows(translation);
    rows = ai;
    auto* preset = bindStrCombo(rows, "ai_api_preset", QStringLiteral("AI 厂商预设"), data_.ai_api_preset,
        {{QStringLiteral("OpenAI · gpt-4o-mini（均衡高性价比）"), "openai"}, {QStringLiteral("OpenAI · gpt-4.1-nano（极速省 Token 推荐）"), "openai_nano"}, {QStringLiteral("DeepSeek (深度求索 V3)"), "deepseek"}, {QStringLiteral("阿里云百炼 (通义千问)"), "dashscope"}, {QStringLiteral("SiliconFlow (硅基流动)"), "siliconflow"}, {QStringLiteral("智谱 AI (GLM-4-Flash 免费)"), "zhipu"}, {QStringLiteral("本地 Ollama (免 API Key)"), "ollama"}, {QStringLiteral("自定义 AI 大模型地址"), "custom"}});
    bindString(rows, "ai_api_base_url", QStringLiteral("Base URL"), data_.ai_api_base_url);
    bindString(rows, "ai_api_key", QStringLiteral("API Key"), data_.ai_api_key, true);
    bindString(rows, "ai_model", QStringLiteral("模型"), data_.ai_model);
    translation->addRow(ai);

    probeConnectivityBtn_ = new QPushButton(QStringLiteral("测试连通性"), translation);
    probeConnectivityBtn_->setObjectName(QStringLiteral("probeConnectivityButton"));
    connect(probeConnectivityBtn_, &QPushButton::clicked, this, &SettingsDialogShell::beginConnectivityProbe);
    translation->addRow(probeConnectivityBtn_);
    connectivityStatusLbl_ = new QLabel(translation);
    connectivityStatusLbl_->setObjectName(QStringLiteral("connectivityStatusLabel"));
    connectivityStatusLbl_->setWordWrap(true);
    translation->addRow(connectivityStatusLbl_);
    SettingsRows::setRowVisible(connectivityStatusLbl_, false);

    const auto refreshProvider = [provider, vision, local, youdao, baidu, ai]() {
        const auto name = provider->currentData().toString();
        SettingsRows::setRowVisible(local, name == QStringLiteral("local"));
        SettingsRows::setRowVisible(youdao, name == QStringLiteral("youdao"));
        SettingsRows::setRowVisible(baidu, name == QStringLiteral("baidu"));
        SettingsRows::setRowVisible(ai, name == QStringLiteral("ai"));
        SettingsRows::setRowVisible(vision, name == QStringLiteral("ai") || name == QStringLiteral("local"));
    };
    refreshProvider();
    connect(provider, &QComboBox::currentIndexChanged, this, refreshProvider);
    syncUiCallbacks_.push_back(refreshProvider);

    auto* urlEdit = fieldControl<QLineEdit>("ai_api_base_url");
    auto* modelEdit = fieldControl<QLineEdit>("ai_model");
    auto* keyEdit = fieldControl<QLineEdit>("ai_api_key");
    connect(preset, &QComboBox::currentIndexChanged, this, [this, preset, urlEdit, modelEdit, keyEdit](int index) {
        if (loadingUi_ || index < 0) return;
        const auto selected = preset->currentData().toString();
        struct Preset { const char* key; const char* url; const char* model; };
        static constexpr Preset defaults[] = {
            {"openai", "https://api.openai.com/v1", "gpt-4o-mini"},
            {"openai_nano", "https://api.openai.com/v1", "gpt-4.1-nano"},
            {"deepseek", "https://api.deepseek.com/v1", "deepseek-chat"},
            {"dashscope", "https://dashscope.aliyuncs.com/compatible-mode/v1", "qwen-plus"},
            {"siliconflow", "https://api.siliconflow.cn/v1", "Qwen/Qwen2.5-7B-Instruct"},
            {"zhipu", "https://open.bigmodel.cn/api/paas/v4", "glm-4-flash"},
            {"ollama", "http://127.0.0.1:11434/v1", "qwen2.5:7b"},
        };
        for (const auto& item : defaults) {
            if (selected != QLatin1StringView(item.key)) continue;
            data_.ai_api_base_url = item.url;
            data_.ai_model = item.model;
            data_.ai_api_key.clear();
            urlEdit->setText(QString::fromLatin1(item.url));
            modelEdit->setText(QString::fromLatin1(item.model));
            keyEdit->clear();
            notifyFieldMutated();
            break;
        }
    });
}

void SettingsDialogShell::beginConnectivityProbe() {
    if (translationProbe_) return;
    if (!translationWorker_) {
        probeTranslationConnectivity();
        return;
    }
    const auto submitted = data_;
    probeConnectivityBtn_->setEnabled(false);
    connectivityStatusLbl_->setStyleSheet({});
    connectivityStatusLbl_->setText(QStringLiteral("正在发送固定测试内容…"));
    connectivityStatusLbl_->show();
    SettingsRows::setRowVisible(connectivityStatusLbl_, true);
    translationProbe_ = translationWorker_->submitProbe(*this, makeTranslateRequest(submitted),
        [this, submitted](contracts::ConnectivityReport report) {
            translationProbe_.reset();
            probeConnectivityBtn_->setEnabled(true);
            if (data_ != submitted) {
                connectivityStatusLbl_->setText(QStringLiteral("配置已更改，请重新测试。"));
            } else {
                showConnectivityResult(report);
            }
        });
}

void SettingsDialogShell::cancelConnectivityProbe() {
    if (!translationProbe_) return;
    translationProbe_->request_stop();
    translationProbe_.reset();
    probeConnectivityBtn_->setEnabled(true);
    connectivityStatusLbl_->hide();
    SettingsRows::setRowVisible(connectivityStatusLbl_, false);
}

contracts::ConnectivityReport SettingsDialogShell::probeTranslationConnectivity() {
    if (!translator_) return {false, 0, 0, "No translator service"};
    const auto report = translator_->verifyConnectivity(makeTranslateRequest(data_));
    showConnectivityResult(report);
    return report;
}

void SettingsDialogShell::showConnectivityResult(const contracts::ConnectivityReport& report) {
    connectivityStatusLbl_->show();
    SettingsRows::setRowVisible(connectivityStatusLbl_, true);
    if (report.ok) {
        connectivityStatusLbl_->setStyleSheet(QStringLiteral("color: #15803d; font-weight: 600;"));
        connectivityStatusLbl_->setText(
            QStringLiteral("连通正常 · HTTP %1 · %2 ms").arg(report.httpStatus).arg(report.latencyMs));
    } else {
        connectivityStatusLbl_->setStyleSheet(QStringLiteral("color: #dc2626; font-weight: 600;"));
        connectivityStatusLbl_->setText(QStringLiteral("连通失败 (%1): %2")
            .arg(report.httpStatus).arg(QString::fromStdString(report.message)));
    }
}

}  // namespace pixelpin::ui
