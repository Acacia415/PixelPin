"""Application language, standard OCR language catalog, and D-drive model discovery."""
from dataclasses import dataclass
import json
from pathlib import Path
import re

FOLLOW_SOFTWARE = 'follow_software'
APPLICATION_LANGUAGE = 'zh-Hans-CN'  # Current product UI is Chinese.


@dataclass(frozen=True)
class OcrLanguageSpec:
    tag: str
    display_name: str
    aliases: tuple[str, ...] = ()
    supports_vertical: bool = False


@dataclass(frozen=True)
class OcrLanguageStatus:
    tag: str
    display_name: str
    installed: bool
    source: str
    detail: str = ''


OCR_LANGUAGE_CATALOG: tuple[OcrLanguageSpec, ...] = (
    OcrLanguageSpec('zh-Hans-CN', '简体中文', ('zh-cn', 'zh-hans', 'zh-chs', 'zh'), supports_vertical=True),
    OcrLanguageSpec('zh-Hant-TW', '繁体中文', ('zh-tw', 'zh-hk', 'zh-hant', 'zh-cht'), supports_vertical=True),
    OcrLanguageSpec('en-US', 'English', ('en', 'en-gb', 'en-au', 'en-ca')),
    OcrLanguageSpec('ja-JP', '日本語', ('ja',), supports_vertical=True),
    OcrLanguageSpec('ko-KR', '한국어', ('ko',), supports_vertical=True),
    OcrLanguageSpec('fr-FR', 'Français', ('fr', 'fr-ca')),
    OcrLanguageSpec('de-DE', 'Deutsch', ('de',)),
    OcrLanguageSpec('es-ES', 'Español', ('es', 'es-mx')),
    OcrLanguageSpec('ru-RU', 'Русский', ('ru',)),
    OcrLanguageSpec('pt-BR', 'Português', ('pt', 'pt-pt')),
    OcrLanguageSpec('it-IT', 'Italiano', ('it',)),
    OcrLanguageSpec('vi-VN', 'Tiếng Việt', ('vi',)),
    OcrLanguageSpec('th-TH', 'ไทย', ('th',)),
    OcrLanguageSpec('ar-SA', 'العربية', ('ar',)),
    OcrLanguageSpec('nl-NL', 'Nederlands', ('nl',)),
    OcrLanguageSpec('pl-PL', 'Polski', ('pl',)),
)


def valid_ocr_language(value):
    return (
        isinstance(value, str)
        and len(value) <= 64
        and (
            value == FOLLOW_SOFTWARE
            or bool(re.fullmatch(r'[A-Za-z]{2,3}(?:-[A-Za-z0-9]{2,8})*', value))
        )
    )


def canonical_language_spec(tag: str) -> OcrLanguageSpec | None:
    if not isinstance(tag, str) or not tag:
        return None
    lowered = tag.casefold()
    for spec in OCR_LANGUAGE_CATALOG:
        if spec.tag.casefold() == lowered or lowered in spec.aliases:
            return spec
    return None


def canonical_language_name(tag: str, fallback: str | None = None) -> str:
    spec = canonical_language_spec(tag)
    if spec is not None:
        return spec.display_name
    return tag if fallback is None else fallback


def resolve_ocr_language(value, application_language=APPLICATION_LANGUAGE):
    if not valid_ocr_language(value):
        raise ValueError('无效的文字识别语言')
    return application_language if value == FOLLOW_SOFTWARE else value


def resolve_ocr_language_for_settings(settings, override_value=None):
    from core.system_misc import app_language_to_ocr_tag

    raw_ocr_lang = (
        override_value
        if override_value is not None
        else getattr(settings, 'ocr_language', FOLLOW_SOFTWARE)
    )
    app_lang_tag = app_language_to_ocr_tag(getattr(settings, 'app_language', 'auto'))
    return resolve_ocr_language(raw_ocr_lang, application_language=app_lang_tag)


def custom_ocr_models_dir() -> Path:
    from utils.settings import data_directory
    from utils.storage_policy import require_storage_path

    return require_storage_path(data_directory() / 'ocr_models', '本地扩展识别模型目录')


def discover_custom_ocr_models(models_dir: Path | None = None) -> tuple[tuple[str, str, Path], ...]:
    """Read-only scan of local offline custom ONNX language packages."""
    from utils.storage_policy import is_storage_path_allowed

    try:
        root = custom_ocr_models_dir() if models_dir is None else Path(models_dir).resolve()
    except (OSError, ValueError):
        return ()
    if not is_storage_path_allowed(root) or not root.is_dir():
        return ()

    discovered: list[tuple[str, str, Path]] = []
    seen: set[str] = set()
    try:
        entries = sorted(root.iterdir(), key=lambda p: p.name.casefold())
    except OSError:
        return ()

    for entry in entries:
        try:
            resolved = entry.resolve()
            if not resolved.is_relative_to(root):
                continue
            if entry.is_file() and entry.suffix.lower() == '.onnx' and resolved.stat().st_size > 0:
                tag = entry.stem
                if valid_ocr_language(tag) and tag != FOLLOW_SOFTWARE and tag.casefold() not in seen:
                    seen.add(tag.casefold())
                    discovered.append((tag, canonical_language_name(tag), resolved))
            elif entry.is_dir():
                tag = entry.name
                manifest_name = None
                manifest_path = resolved / 'manifest.json'
                if manifest_path.is_file() and manifest_path.resolve().is_relative_to(root):
                    if manifest_path.stat().st_size <= 16384:
                        payload = json.loads(manifest_path.read_text(encoding='utf-8'))
                        if isinstance(payload, dict):
                            if isinstance(payload.get('tag'), str):
                                tag = payload['tag']
                            if isinstance(payload.get('name'), str) and payload['name'].strip():
                                manifest_name = payload['name'].strip()
                onnx_files = [
                    f.resolve()
                    for f in resolved.glob('*.onnx')
                    if f.is_file() and f.resolve().is_relative_to(root) and f.stat().st_size > 0
                ]
                if (
                    onnx_files
                    and valid_ocr_language(tag)
                    and tag != FOLLOW_SOFTWARE
                    and tag.casefold() not in seen
                ):
                    seen.add(tag.casefold())
                    display = manifest_name or canonical_language_name(tag)
                    discovered.append((tag, display, onnx_files[0]))
        except (OSError, ValueError, TypeError):
            continue
    return tuple(discovered)


def build_language_catalog_status(
    installed_languages=(),
    *,
    local_ready: bool = False,
    local_pairs=(),
    custom_models=(),
) -> tuple[OcrLanguageStatus, ...]:
    local_map = {tag.casefold(): (tag, name) for tag, name in (local_pairs if local_ready else ())}
    custom_map = {tag.casefold(): (tag, name, str(path)) for tag, name, path in custom_models}
    winrt_map = {
        tag.casefold(): (tag, name)
        for tag, name in installed_languages
        if valid_ocr_language(tag) and tag != FOLLOW_SOFTWARE
    }

    statuses: list[OcrLanguageStatus] = []
    covered: set[str] = set()

    for spec in OCR_LANGUAGE_CATALOG:
        keys = (spec.tag.casefold(),) + spec.aliases
        covered.update(keys)
        local_hit = next((local_map[k] for k in keys if k in local_map), None)
        custom_hit = next((custom_map[k] for k in keys if k in custom_map), None)
        winrt_hit = next((winrt_map[k] for k in keys if k in winrt_map), None)

        if local_hit is not None:
            statuses.append(
                OcrLanguageStatus(
                    local_hit[0],
                    spec.display_name,
                    True,
                    'local_onnx',
                    '内置本地神经网络模型（RapidOCR PP-OCRv6）',
                )
            )
        elif custom_hit is not None:
            statuses.append(
                OcrLanguageStatus(
                    custom_hit[0],
                    custom_hit[1] or spec.display_name,
                    True,
                    'custom_onnx',
                    f'本地离线扩展模型（{Path(custom_hit[2]).name}）',
                )
            )
        elif winrt_hit is not None:
            statuses.append(
                OcrLanguageStatus(
                    winrt_hit[0],
                    winrt_hit[1] or spec.display_name,
                    True,
                    'winrt',
                    'Windows 本地系统 OCR 语言组件',
                )
            )
        else:
            statuses.append(
                OcrLanguageStatus(
                    spec.tag,
                    spec.display_name,
                    False,
                    'uninstalled',
                    '未安装（可放入 ocr_models 离线模型包或启用系统语言组件）',
                )
            )

    for key, (tag, name, path_str) in custom_map.items():
        if key not in covered:
            covered.add(key)
            statuses.append(
                OcrLanguageStatus(
                    tag,
                    name,
                    True,
                    'custom_onnx',
                    f'本地离线扩展模型（{Path(path_str).name}）',
                )
            )

    for key, (tag, name) in winrt_map.items():
        if key not in covered:
            covered.add(key)
            statuses.append(
                OcrLanguageStatus(
                    tag,
                    name or canonical_language_name(tag),
                    True,
                    'winrt',
                    'Windows 本地系统 OCR 语言组件',
                )
            )
    return tuple(statuses)
