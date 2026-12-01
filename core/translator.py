"""Memory-only screenshot translation with local and user-configured backends."""
from __future__ import annotations

import base64
from contextlib import contextmanager
from dataclasses import dataclass, replace
from functools import lru_cache
import hashlib
from io import BytesIO
import json
import logging
import re
from threading import Event
import time
from typing import Callable, Sequence
import urllib.error
import urllib.parse
import urllib.request
import uuid

from PySide6.QtCore import QBuffer, QIODevice, QObject, QThread, Qt, Signal, Slot
from PySide6.QtGui import QImage
from urllib3 import PoolManager, ProxyManager, Timeout, make_headers
from urllib3.exceptions import HTTPError as PooledHTTPError

from core.geometry import PixelRect
from core.network_proxy import (
    ProxyType,
    _build_http_proxy_url,
    _Socks5HTTPHandler,
    _Socks5HTTPSHandler,
    make_proxy_http_open,
    parse_network_proxy,
)
from core.ocr import OcrLine, OcrResult, encode_qimage_png_bytes
from core.ocr_backend import recognize_text as recognize_image_ocr
from core.ocr_text import located_ocr_paragraphs
from utils.settings import Settings
from utils.ssl_compat import shared_ssl_context

log = logging.getLogger(__name__)

SOURCE_LANGUAGES: tuple[tuple[str, str], ...] = (
    ("auto", "自动检测"),
    ("zh-CHS", "简体中文"),
    ("zh-CHT", "繁体中文"),
    ("en", "英语 (English)"),
    ("ja", "日语 (日本語)"),
    ("ko", "韩语 (한국어)"),
    ("fr", "法语 (Français)"),
    ("de", "德语 (Deutsch)"),
    ("es", "西班牙语 (Español)"),
    ("ru", "俄语 (Русский)"),
)

TARGET_LANGUAGES: tuple[tuple[str, str], ...] = SOURCE_LANGUAGES[1:]

LANGUAGE_NAMES: dict[str, str] = dict(SOURCE_LANGUAGES)

AI_API_PRESETS: tuple[tuple[str, str, str, str], ...] = (
    ("openai", "OpenAI · gpt-4o-mini（均衡高性价比）", "https://api.openai.com/v1", "gpt-4o-mini"),
    ("openai_nano", "OpenAI · gpt-4.1-nano（极速省 Token 推荐）", "https://api.openai.com/v1", "gpt-4.1-nano"),
    ("deepseek", "DeepSeek (深度求索 V3)", "https://api.deepseek.com/v1", "deepseek-chat"),
    ("dashscope", "阿里云百炼 (通义千问)", "https://dashscope.aliyuncs.com/compatible-mode/v1", "qwen-plus"),
    ("siliconflow", "SiliconFlow (硅基流动)", "https://api.siliconflow.cn/v1", "Qwen/Qwen2.5-7B-Instruct"),
    ("zhipu", "智谱 AI (GLM-4-Flash 免费)", "https://open.bigmodel.cn/api/paas/v4", "glm-4-flash"),
    ("ollama", "本地 Ollama (免 API Key)", "http://127.0.0.1:11434/v1", "qwen2.5:7b"),
    ("custom", "自定义 AI 大模型地址", "", ""),
)

_BAIDU_LANG_MAP: dict[str, str] = {
    "auto": "auto",
    "zh-CHS": "zh",
    "zh-CHT": "cht",
    "en": "en",
    "ja": "jp",
    "ko": "kor",
    "fr": "fra",
    "de": "de",
    "es": "spa",
    "ru": "ru",
}

_BAIDU_ERROR_MESSAGES: dict[str, str] = {
    "52001": "请求超时，请稍后重试",
    "52002": "百度翻译系统内部错误，请重试",
    "52003": "百度翻译 APP ID 未授权或填写有误，请核对控制台信息",
    "54000": "必填参数为空",
    "54001": "百度翻译签名校验失败，请检查密钥 (Secret Key) 是否填写正确",
    "54003": "访问频率受限，请降低调用频率或在百度翻译控制台升级为高级版",
    "54004": "百度翻译账户余额或当月免费字符额度不足",
    "54005": "长文本请求过于频繁，请稍后重试",
    "58000": "客户端 IP 非法：请在百度翻译开放平台后台清空「服务器地址」IP 白名单",
    "58001": "百度翻译不支持当前目标语言方向",
    "58002": "通用文本翻译服务已关闭，请前往百度翻译管理控制台开启",
    "90107": "百度翻译实名认证尚未通过或未生效",
}

_YOUDAO_ERROR_MESSAGES: dict[str, str] = {
    "101": "缺少必填参数",
    "102": "不支持的语言类型",
    "103": "翻译文本过长",
    "108": "有道智云应用 ID (APP ID) 无效，请核对设置",
    "110": "当前应用未绑定有道文本翻译服务实例",
    "111": "开发者账号无效",
    "113": "待翻译内容不能为空",
    "202": "有道签名校验失败，请检查应用密钥 (Secret Key) 是否填写正确",
    "206": "时间戳无效，请检查系统时间",
    "401": "有道智云账户已经欠费或额度不足",
    "411": "有道接口访问频率受限，请稍后重试",
}

_THINK_TAG_RE = re.compile(r"<think>.*?</think>", re.DOTALL | re.IGNORECASE)
_CODE_FENCE_RE = re.compile(r"^```(?:json)?\s*|\s*```$", re.IGNORECASE)
_VISION_MAX_SIDE = 960
_VISION_JPEG_QUALITY = 75
_JSON_DECODER = json.JSONDecoder()
_TRANSLATION_ARRAY = re.compile(r'^(?:\{\s*"translations"\s*:\s*)?\[\s*')
_VISION_BLOCK_ARRAY = re.compile(r'^\{\s*"blocks"\s*:\s*\[\s*')


@dataclass(frozen=True)
class TranslatedBlock:
    source: str
    translation: str
    rect: PixelRect | None = None
    source_line_height: int | None = None


@dataclass(frozen=True)
class TranslationOutcome:
    provider: str           # "local" | "youdao" | "ai"
    engine_label: str       # e.g. "有道翻译" / "AI · deepseek-chat"
    source_lang: str
    target_lang: str
    blocks: tuple[TranslatedBlock, ...]
    elapsed_ms: float

    @property
    def source_text(self) -> str:
        return "\n".join(block.source for block in self.blocks if block.source.strip())

    @property
    def translated_text(self) -> str:
        return "\n".join(block.translation for block in self.blocks if block.translation.strip())

    @property
    def has_boxes(self) -> bool:
        return any(block.rect is not None for block in self.blocks)


def detect_dominant_language(text: str) -> str:
    """Lightweight script detector for smart target-language fallback (zh <-> en)."""
    sample = "".join(ch for ch in (text or "") if not ch.isspace())
    if not sample:
        return "en"
    total = len(sample)
    han = sum(1 for ch in sample if "\u4e00" <= ch <= "\u9fff")
    kana = sum(1 for ch in sample if "\u3040" <= ch <= "\u30ff")
    hangul = sum(1 for ch in sample if "\uac00" <= ch <= "\ud7af")
    latin = sum(1 for ch in sample if ("a" <= ch.lower() <= "z"))
    if kana / total >= 0.12:
        return "ja"
    if hangul / total >= 0.15:
        return "ko"
    if han / total >= 0.25:
        return "zh-CHS"
    if latin / total >= 0.45:
        return "en"
    return "auto"


def resolve_effective_target_lang(
    text: str,
    source_lang: str,
    target_lang: str,
    fallback_lang: str = "en",
    *,
    enable_fallback: bool = True,
) -> str:
    """When detected source matches target_lang (e.g. Chinese -> zh-CHS), switch to fallback_lang (REA 0x1404aa7a0)."""
    if not enable_fallback:
        return target_lang
    effective_src = detect_dominant_language(text) if source_lang == "auto" else source_lang
    target_is_zh = target_lang.startswith("zh")
    src_is_zh = effective_src.startswith("zh")
    if (target_is_zh and src_is_zh) or (effective_src == target_lang):
        if fallback_lang and fallback_lang != target_lang:
            return fallback_lang
        return "en" if target_is_zh else "zh-CHS"
    return target_lang


def build_chat_completions_url(base_url: str) -> str:
    """Normalize OpenAI-compatible Base URL to its full /chat/completions endpoint."""
    cleaned = (base_url or "").strip().rstrip("/")
    if not cleaned:
        raise ValueError("请先在「设置 -> 翻译与 AI 接口」填写 AI 接口地址 (Base URL)")
    if not (cleaned.startswith("http://") or cleaned.startswith("https://")):
        raise ValueError("AI 接口地址必须以 http:// 或 https:// 开头")
    parsed = urllib.parse.urlsplit(cleaned)
    if not parsed.hostname or parsed.username or parsed.password or parsed.query or parsed.fragment:
        raise ValueError("AI Base URL 只填写服务地址，密钥请使用专用输入框")
    if cleaned.endswith("/chat/completions"):
        return cleaned
    if re.search(r"/v\d+(?:beta\d*)?$", cleaned):
        return f"{cleaned}/chat/completions"
    return f"{cleaned}/v1/chat/completions"


def _is_local_endpoint(url: str) -> bool:
    try:
        host = (urllib.parse.urlparse(url).hostname or "").lower()
    except Exception:
        return False
    return host in ("127.0.0.1", "localhost", "::1")


def _default_http_open(request: urllib.request.Request, timeout: float) -> bytes:
    context = shared_ssl_context(for_urllib3=False) if request.full_url.lower().startswith("https:") else None
    with urllib.request.urlopen(request, timeout=timeout, context=context) as response:
        return response.read()


def youdao_v3_truncate(q: str) -> str:
    if len(q) <= 20:
        return q
    return f"{q[:10]}{len(q)}{q[-10:]}"


def build_youdao_v3_payload(
    query: str,
    source_lang: str,
    target_lang: str,
    app_key: str,
    app_secret: str,
    *,
    salt: str | None = None,
    curtime: str | None = None,
) -> dict[str, str]:
    salt_val = salt or uuid.uuid4().hex
    curtime_val = curtime or str(int(time.time()))
    raw_sign = f"{app_key}{youdao_v3_truncate(query)}{salt_val}{curtime_val}{app_secret}"
    sign = hashlib.sha256(raw_sign.encode("utf-8")).hexdigest()
    return {
        "q": query,
        "from": source_lang or "auto",
        "to": target_lang,
        "appKey": app_key,
        "salt": salt_val,
        "sign": sign,
        "signType": "v3",
        "curtime": curtime_val,
    }



class YoudaoTranslator:
    """Youdao official OpenAPI v3, using only user-supplied credentials."""

    OPENAPI_URL = "https://openapi.youdao.com/api"

    def __init__(
        self,
        *,
        use_custom_key: bool = False,
        app_key: str = "",
        app_secret: str = "",
        http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
        timeout: float = 12.0,
    ) -> None:
        self.use_custom_key = bool(use_custom_key)
        self.app_key = (app_key or "").strip()
        self.app_secret = (app_secret or "").strip()
        self.http_open = http_open
        self.timeout = timeout

    def translate_lines(
        self,
        lines: Sequence[str],
        source_lang: str = "auto",
        target_lang: str = "zh-CHS",
    ) -> list[str]:
        non_empty = [" ".join(line.splitlines()).strip() for line in lines if line and line.strip()]
        if not non_empty:
            return []
        joined = "\n".join(non_empty)
        if not self.app_key or not self.app_secret:
            raise ValueError("有道翻译需要配置有道智云 APP ID 与应用密钥 (Secret Key)；免费离线翻译可选择本地 Ollama")
        return self._translate_openapi_v3(non_empty, joined, source_lang, target_lang)

    def _translate_openapi_v3(
        self,
        lines: Sequence[str],
        joined: str,
        source_lang: str,
        target_lang: str,
    ) -> list[str]:
        form = build_youdao_v3_payload(joined, source_lang, target_lang, self.app_key, self.app_secret)
        encoded = urllib.parse.urlencode(form).encode("utf-8")
        req = urllib.request.Request(
            self.OPENAPI_URL,
            data=encoded,
            headers={"Content-Type": "application/x-www-form-urlencoded; charset=utf-8"},
            method="POST",
        )
        raw = self._execute(req)
        data = json.loads(raw.decode("utf-8", errors="replace"))
        err_code = str(data.get("errorCode", "0"))
        if err_code != "0":
            reason = _YOUDAO_ERROR_MESSAGES.get(err_code, f"错误码 {err_code}")
            raise RuntimeError(f"有道智云接口返回错误：{reason}")
        trans_list = data.get("translation") or []
        combined = "\n".join(str(item) for item in trans_list)
        split_lines = [seg.strip() for seg in combined.splitlines() if seg.strip()]
        return _align_line_count(lines, split_lines)

    def _execute(self, req: urllib.request.Request) -> bytes:
        try:
            return self.http_open(req, self.timeout)
        except urllib.error.HTTPError as exc:
            raise RuntimeError(f"有道翻译网络请求失败 (HTTP {exc.code})") from exc
        except urllib.error.URLError as exc:
            raise RuntimeError(f"无法连接有道翻译服务：{exc.reason}") from exc


def build_baidu_payload(
    query: str,
    source_lang: str,
    target_lang: str,
    app_id: str,
    app_secret: str,
    *,
    salt: str | None = None,
) -> dict[str, str]:
    salt_val = salt or str(uuid.uuid4().int % 1_000_000_000 + 100_000_000)
    raw_sign = f"{app_id}{query}{salt_val}{app_secret}"
    sign = hashlib.md5(raw_sign.encode("utf-8")).hexdigest()
    from_code = _BAIDU_LANG_MAP.get(source_lang or "auto", source_lang or "auto")
    to_code = _BAIDU_LANG_MAP.get(target_lang or "zh-CHS", target_lang or "zh")
    return {
        "q": query,
        "from": from_code,
        "to": to_code,
        "appid": app_id,
        "salt": salt_val,
        "sign": sign,
    }


class BaiduTranslator:
    """Baidu Fanyi Open Platform VIP API, using user-supplied APP ID and Secret Key."""

    OPENAPI_URL = "https://fanyi-api.baidu.com/api/trans/vip/translate"

    def __init__(
        self,
        *,
        app_id: str = "",
        app_secret: str = "",
        http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
        timeout: float = 12.0,
    ) -> None:
        self.app_id = (app_id or "").strip()
        self.app_secret = (app_secret or "").strip()
        self.http_open = http_open
        self.timeout = timeout

    def translate_lines(
        self,
        lines: Sequence[str],
        source_lang: str = "auto",
        target_lang: str = "zh-CHS",
    ) -> list[str]:
        non_empty = [" ".join(line.splitlines()).strip() for line in lines if line and line.strip()]
        if not non_empty:
            return []
        if not self.app_id or not self.app_secret:
            raise ValueError("百度翻译需要填写百度翻译开放平台 APP ID 与密钥 (Secret Key)")
        joined = "\n".join(non_empty)
        form = build_baidu_payload(joined, source_lang, target_lang, self.app_id, self.app_secret)
        encoded = urllib.parse.urlencode(form).encode("utf-8")
        req = urllib.request.Request(
            self.OPENAPI_URL,
            data=encoded,
            headers={"Content-Type": "application/x-www-form-urlencoded; charset=utf-8"},
            method="POST",
        )
        raw = self._execute(req)
        data = json.loads(raw.decode("utf-8", errors="replace"))
        err_code = str(data.get("error_code", "") or "")
        if err_code and err_code != "52000":
            err_msg = str(data.get("error_msg") or "").strip()
            reason = _BAIDU_ERROR_MESSAGES.get(err_code) or (
                f"错误码 {err_code} ({err_msg})" if err_msg else f"错误码 {err_code}"
            )
            raise RuntimeError(f"百度翻译接口返回错误：{reason}")
        trans_items = data.get("trans_result") or []
        split_lines = [
            str(item.get("dst", "")).strip()
            for item in trans_items
            if isinstance(item, dict) and str(item.get("dst", "")).strip()
        ]
        return _align_line_count(non_empty, split_lines)

    def _execute(self, req: urllib.request.Request) -> bytes:
        try:
            return self.http_open(req, self.timeout)
        except urllib.error.HTTPError as exc:
            raise RuntimeError(f"百度翻译网络请求失败 (HTTP {exc.code})") from exc
        except urllib.error.URLError as exc:
            raise RuntimeError(f"无法连接百度翻译服务：{exc.reason}") from exc


def _strip_llm_wrappers(content: str) -> str:
    cleaned = _THINK_TAG_RE.sub("", content or "").strip()
    cleaned = _CODE_FENCE_RE.sub("", cleaned).strip()
    return cleaned


def _align_line_count(sources: Sequence[str], translated: Sequence[str]) -> list[str]:
    if len(translated) == len(sources) and all(str(item).strip() for item in translated):
        return list(translated)
    if not translated or not any(str(item).strip() for item in translated):
        raise RuntimeError("翻译服务返回空译文，请重试或更换模型")
    if len(sources) == 1:
        return [" ".join(translated)]
    raise RuntimeError("译文行数与原文不一致，请重试或更换模型")


def _compact_json(value) -> str:
    return json.dumps(value, ensure_ascii=False, separators=(",", ":"))


def _vision_image(image: QImage) -> bytes:
    if max(image.width(), image.height()) > _VISION_MAX_SIDE:
        image = image.scaled(
            _VISION_MAX_SIDE, _VISION_MAX_SIDE,
            Qt.AspectRatioMode.KeepAspectRatio,
            Qt.TransformationMode.SmoothTransformation,
        )
    buffer = QBuffer()
    buffer.open(QIODevice.OpenModeFlag.WriteOnly)
    if not image.save(buffer, "JPEG", _VISION_JPEG_QUALITY):
        raise ValueError("无法编码翻译所需的截图")
    return bytes(buffer.data())


@lru_cache(maxsize=1)
def _direct_ai_connections():
    return PoolManager(num_pools=8, maxsize=4, ssl_context=shared_ssl_context(for_urllib3=True))


@lru_cache(maxsize=4)
def _proxy_connections(proxy_url):
    parsed = urllib.parse.urlsplit(proxy_url)
    headers = None
    if parsed.username is not None:
        user = urllib.parse.unquote(parsed.username)
        password = urllib.parse.unquote(parsed.password or "")
        headers = make_headers(proxy_basic_auth=f"{user}:{password}")
        parsed = parsed._replace(netloc=parsed.netloc.rsplit("@", 1)[-1])
    return ProxyManager(
        parsed.geturl(),
        proxy_headers=headers,
        num_pools=4,
        maxsize=4,
        ssl_context=shared_ssl_context(for_urllib3=True),
    )


@contextmanager
def _open_ai_response(request, timeout, proxy):
    url = request.full_url
    target = urllib.parse.urlsplit(url)
    manager = _direct_ai_connections()
    if not _is_local_endpoint(url):
        if proxy.proxy_type == ProxyType.SOCKS5:
            if not proxy.has_valid_endpoint:
                raise ValueError("Socks5 代理未配置有效的服务器地址与端口（1～65535）")
            opener = urllib.request.build_opener(
                urllib.request.ProxyHandler({}),
                _Socks5HTTPHandler(proxy), _Socks5HTTPSHandler(proxy),
            )
            with opener.open(request, timeout=timeout) as response:
                yield response
            return
        if proxy.proxy_type == ProxyType.HTTP:
            if not proxy.has_valid_endpoint:
                raise ValueError("HTTP 代理未配置有效的服务器地址与端口（1～65535）")
            manager = _proxy_connections(_build_http_proxy_url(proxy))
        elif proxy.proxy_type == ProxyType.SYSTEM and not urllib.request.proxy_bypass(target.netloc):
            proxy_url = urllib.request.getproxies().get(target.scheme)
            if proxy_url:
                if "://" not in proxy_url:
                    proxy_url = f"http://{proxy_url}"
                manager = _proxy_connections(proxy_url)

    response = manager.request(
        "POST", url, body=request.data, headers=dict(request.header_items()),
        timeout=Timeout(connect=min(10.0, timeout), read=timeout),
        preload_content=False, retries=False, redirect=False,
    )
    try:
        yield response
    finally:
        response.close()
        response.release_conn()


class _AiRequestError(RuntimeError):
    def __init__(self, status, raw):
        self.status = status
        try:
            data = json.loads(raw)
        except ValueError:
            data = {}
        error = data.get("error") if isinstance(data, dict) else None
        if isinstance(error, dict):
            self.param = str(error.get("param") or "")
            detail = str(error.get("message") or error.get("code") or "")
        else:
            self.param = ""
            detail = str(error or (data.get("message") if isinstance(data, dict) else "") or "")
            if not detail and status in (400, 422, 501):
                detail = raw.decode("utf-8", errors="replace").strip()
        self.detail = detail[:500]
        suffix = f"：{self.detail}" if self.detail else ""
        super().__init__(f"AI 接口请求失败 (HTTP {status}){suffix}")

    def rejects(self, parameter):
        if self.status not in (400, 422, 501):
            return False
        if self.param == parameter:
            return True
        detail = self.detail.lower()
        return re.search(rf"\b{parameter}\w*\b", detail) and any(
            word in detail for word in (
                "unsupported", "not support", "not implemented", "not allowed",
                "not permitted", "unknown", "unrecognized", "invalid", "must be",
                "only supported", "extra input", "unexpected", "不支持",
            )
        )


class _CancelledTranslation(Exception):
    pass


def _check_cancelled(cancelled):
    if cancelled is not None and cancelled():
        raise _CancelledTranslation()


def _chat_content(value):
    if isinstance(value, list):
        return "".join(
            str(part.get("text") or "") for part in value if isinstance(part, dict)
        )
    return value if isinstance(value, str) else ""


def _sse_events(response, cancelled):
    pending = b""
    fields = []
    while True:
        _check_cancelled(cancelled)
        data = response.read1(8192)
        if not data:
            break
        lines = (pending + data).split(b"\n")
        pending = lines.pop()
        for line in lines:
            line = line.rstrip(b"\r")
            if line.startswith(b"data:"):
                fields.append(line[5:].lstrip(b" "))
            elif not line and fields:
                yield b"\n".join(fields)
                fields.clear()
    if pending.startswith(b"data:"):
        fields.append(pending[5:].lstrip(b" ").rstrip(b"\r"))
    if fields:
        yield b"\n".join(fields)


def _stream_content(response, on_delta, cancelled):
    fragments = []
    finished = False
    for event in _sse_events(response, cancelled):
        _check_cancelled(cancelled)
        if event == b"[DONE]":
            finished = True
            continue
        data = json.loads(event)
        if data.get("error"):
            raise RuntimeError("AI 接口在输出译文时返回错误，请检查服务状态")
        choices = data.get("choices") or []
        if not choices:
            continue
        choice = choices[0]
        finished = finished or bool(choice.get("finish_reason"))
        delta = _chat_content(
            (choice.get("delta") or choice.get("message") or {}).get("content")
        )
        if delta:
            fragments.append(delta)
            if on_delta is not None:
                on_delta(delta)
    if not finished:
        raise RuntimeError("AI 接口流式响应意外结束")
    return "".join(fragments)


class _StreamingRows:
    """Emit complete JSON entries as soon as their delimiters arrive."""

    def __init__(self, pattern, on_item):
        self.pattern = pattern
        self.on_item = on_item
        self.text = ""
        self.index = 0
        self.reading = False
        self.finished = False

    def feed(self, delta):
        if self.finished:
            return
        self.text += delta
        if not self.reading:
            cleaned = _strip_llm_wrappers(self.text).lstrip()
            match = self.pattern.match(cleaned)
            if match is None:
                return
            self.text = cleaned[match.end():]
            self.reading = True
        while self.text:
            self.text = self.text.lstrip()
            try:
                value, end = _JSON_DECODER.raw_decode(self.text)
            except ValueError:
                return
            remaining = self.text[end:].lstrip()
            if not remaining or remaining[0] not in ",]":
                return
            self.on_item(self.index, value)
            self.index += 1
            self.finished = remaining[0] == "]"
            self.text = "" if self.finished else remaining[1:]


class AiLlmTranslator:
    """Clean-room OpenAI-compatible Chat Completions translator (text lines + optional Vision image mode)."""

    def __init__(
        self,
        *,
        base_url: str,
        api_key: str,
        model: str,
        http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
        timeout: float = 35.0,
        network_proxy: str = "",
    ) -> None:
        self.endpoint = build_chat_completions_url(base_url)
        self.api_key = (api_key or "").strip()
        self.model = (model or "").strip()
        if not self.model:
            raise ValueError("请在「设置 -> 翻译与 AI 接口」填写 AI 模型名称（例如 gpt-4o-mini 或 deepseek-chat）")
        if not self.api_key and not _is_local_endpoint(self.endpoint):
            raise ValueError("请先在「设置 -> 翻译与 AI 接口」填写 AI API Key")
        self.http_open = http_open
        self.timeout = timeout
        self.proxy = parse_network_proxy(network_proxy)

    def translate_lines(
        self,
        lines: Sequence[str],
        source_lang: str = "auto",
        target_lang: str = "zh-CHS",
        *,
        on_row=None,
        cancelled=None,
    ) -> list[str]:
        non_empty = [line.strip() for line in lines if line.strip()]
        if not non_empty:
            return []
        target_name = LANGUAGE_NAMES.get(target_lang, target_lang)
        source_desc = "自动识别源语言" if source_lang == "auto" else LANGUAGE_NAMES.get(source_lang, source_lang)
        system_prompt = (
            f"将 JSON 数组中的每个独立文字块从「{source_desc}」翻译为「{target_name}」。"
            "每个文字块对应一个字符串，只输出与原数组等长、同顺序的 JSON 字符串数组。"
        )
        messages = [
            {"role": "system", "content": system_prompt},
            {"role": "user", "content": _compact_json(non_empty)},
        ]
        return self._translate_rows(messages, non_empty, on_row, cancelled)

    def translate_image_vision(
        self,
        image_bytes: bytes,
        source_lang: str = "auto",
        target_lang: str = "zh-CHS",
        ocr_lines: Sequence[str] = (),
        *,
        on_row=None,
        on_block=None,
        cancelled=None,
    ) -> tuple[list[str], list[str]]:
        """Translate screenshot via multimodal Vision API, aligning to ocr_lines when provided."""
        target_name = LANGUAGE_NAMES.get(target_lang, target_lang)
        source_desc = (
            "自动识别" if source_lang == "auto" else LANGUAGE_NAMES.get(source_lang, source_lang)
        )
        image_format = "png" if image_bytes.startswith(b"\x89PNG") else "jpeg"
        b64_img = base64.b64encode(image_bytes).decode("ascii")
        data_uri = f"data:image/{image_format};base64,{b64_img}"
        image_part = {"type": "image_url", "image_url": {"url": data_uri, "detail": "low"}}
        if ocr_lines:
            prompt = (
                f"参考截图，将下列独立文字块从「{source_desc}」翻译为「{target_name}」。"
                "每个文字块对应一个字符串，只输出与原数组等长、同顺序的 JSON 字符串数组。\n"
                + _compact_json(ocr_lines)
            )
            messages = [{"role": "user", "content": [{"type": "text", "text": prompt}, image_part]}]
            translations = self._translate_rows(messages, ocr_lines, on_row, cancelled)
            return list(ocr_lines), translations

        prompt = (
            f"识别截图文字并逐段从「{source_desc}」翻译为「{target_name}」。"
            '只输出 JSON：{"blocks":[{"source":"原文","translation":"译文"}]}。'
        )
        messages = [{"role": "user", "content": [{"type": "text", "text": prompt}, image_part]}]

        def report(index, value):
            if isinstance(value, dict):
                on_block(
                    index, _chat_content(value.get("source")).strip(),
                    _chat_content(value.get("translation")).strip(),
                )

        rows = _StreamingRows(_VISION_BLOCK_ARRAY, report) if on_block is not None else None
        reply = self._chat_completion(
            messages, on_delta=rows.feed if rows else None, cancelled=cancelled,
        )
        cleaned = _strip_llm_wrappers(reply)
        try:
            obj = json.loads(cleaned)
            raw_blocks = obj.get("blocks") or []
            if isinstance(raw_blocks, list) and raw_blocks:
                srcs = [str(b.get("source", "")).strip() for b in raw_blocks if isinstance(b, dict)]
                tgts = [str(b.get("translation", "")).strip() for b in raw_blocks if isinstance(b, dict)]
                if any(tgts):
                    return srcs, tgts
        except Exception:
            pass
        return ["(图像直译)"], [cleaned or "未识别到可翻译文字"]

    def _translate_rows(self, messages, sources, on_row, cancelled):
        def report(index, value):
            if isinstance(value, str) and value.strip() and index < len(sources):
                on_row(index, value.strip())

        rows = _StreamingRows(_TRANSLATION_ARRAY, report) if on_row is not None else None
        reply = self._chat_completion(
            messages, on_delta=rows.feed if rows else None, cancelled=cancelled,
        )
        translated = self._parse_translations_reply(reply, len(sources))
        return _align_line_count(sources, translated)

    def _parse_translations_reply(self, reply: str, expected_count: int) -> list[str]:
        cleaned = _strip_llm_wrappers(reply)
        # Attempt JSON object or array extraction first.
        for candidate in (cleaned, _extract_json_substring(cleaned)):
            if not candidate:
                continue
            try:
                parsed = json.loads(candidate)
                if isinstance(parsed, dict) and isinstance(parsed.get("translations"), list):
                    return [str(item).strip() for item in parsed["translations"]]
                if isinstance(parsed, list):
                    return [
                        str(item.get("translation", item.get("text", item))).strip()
                        if isinstance(item, dict)
                        else str(item).strip()
                        for item in parsed
                    ]
            except Exception:
                continue
        lines = [line.strip() for line in cleaned.splitlines() if line.strip()]
        if expected_count == 1 and lines:
            return [" ".join(lines)]
        return lines

    def _reasoning_option(self):
        model = self.model.lower().rsplit("/", 1)[-1]
        if model.startswith("gpt-6"):
            return {"reasoning_effort": "none" if model.startswith("gpt-6-luna") else "low"}
        if model.startswith(("gpt-5", "o1", "o3", "o4")):
            return {"reasoning_effort": "low"}
        if model.startswith("deepseek"):
            return {"thinking": {"type": "disabled"}}
        if model.startswith("qwen") and not _is_local_endpoint(self.endpoint):
            return {"enable_thinking": False}
        return {}

    def _chat_completion(self, messages, *, on_delta=None, cancelled=None) -> str:
        payload = {
            "model": self.model,
            "messages": messages,
            "stream": True,
            **self._reasoning_option(),
        }
        while True:
            _check_cancelled(cancelled)
            try:
                return self._send_completion(payload, on_delta, cancelled)
            except _AiRequestError as exc:
                if payload.get("stream") and exc.rejects("stream"):
                    payload.pop("stream")
                    continue
                removable = next(
                    (key for key in self._reasoning_option() if key in payload and exc.rejects(key)),
                    None,
                )
                if removable is None:
                    raise
                if (
                    removable == "reasoning_effort" and payload[removable] == "none"
                    and "low" in exc.detail.lower()
                ):
                    payload[removable] = "low"
                else:
                    payload.pop(removable)

    def _send_completion(self, payload, on_delta, cancelled):
        body = _compact_json(payload).encode("utf-8")
        headers = {
            "Content-Type": "application/json; charset=utf-8",
            "Accept": "text/event-stream, application/json" if payload.get("stream") else "application/json",
            "User-Agent": "PixelPin/1.0",
        }
        if self.api_key:
            headers["Authorization"] = f"Bearer {self.api_key}"
        req = urllib.request.Request(self.endpoint, data=body, headers=headers, method="POST")
        try:
            if self.http_open is not _default_http_open:
                raw = self.http_open(req, self.timeout)
                if raw.lstrip().startswith((b"data:", b":")):
                    return _stream_content(BytesIO(raw), on_delta, cancelled)
            else:
                with _open_ai_response(req, self.timeout, self.proxy) as response:
                    if response.status >= 300:
                        raise _AiRequestError(response.status, response.read(8192))
                    content_type = response.headers.get("Content-Type", "").lower()
                    if "text/event-stream" in content_type:
                        return _stream_content(response, on_delta, cancelled)
                    raw = response.read()
                    if raw.lstrip().startswith((b"data:", b":")):
                        return _stream_content(BytesIO(raw), on_delta, cancelled)
        except urllib.error.HTTPError as exc:
            with exc:
                raise _AiRequestError(exc.code, exc.read(8192)) from exc
        except urllib.error.URLError as exc:
            raise RuntimeError(f"无法连接 AI 接口 ({self.endpoint})：{exc.reason}") from exc
        except (PooledHTTPError, OSError) as exc:
            raise RuntimeError(f"AI 接口连接中断 ({self.endpoint})：{exc}") from exc

        _check_cancelled(cancelled)
        try:
            data = json.loads(raw)
        except ValueError as exc:
            raise RuntimeError("AI 接口返回了无法读取的响应") from exc
        choices = data.get("choices") or []
        if not choices or not isinstance(choices[0], dict):
            raise RuntimeError("AI 接口响应中未包含有效的 choices 结果")
        message = choices[0].get("message") or {}
        return _chat_content(message.get("content"))


def _extract_json_substring(text: str) -> str:
    start_brace = text.find("{")
    end_brace = text.rfind("}")
    if 0 <= start_brace < end_brace:
        return text[start_brace : end_brace + 1]
    start_bracket = text.find("[")
    end_bracket = text.rfind("]")
    if 0 <= start_bracket < end_bracket:
        return text[start_bracket : end_bracket + 1]
    return ""


def translate_screenshot(
    image: QImage,
    settings: Settings,
    *,
    ocr_fn: Callable[[QImage, str], OcrResult] = recognize_image_ocr,
    http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
    cached_ocr: OcrResult | None = None,
    on_progress: Callable[[TranslationOutcome, OcrResult], None] | None = None,
    cancelled: Callable[[], bool] | None = None,
) -> tuple[TranslationOutcome, OcrResult]:
    """Run in-memory OCR + selected translation provider (Youdao or Custom AI LLM) and return aligned blocks."""
    started = time.perf_counter()
    provider = settings.translate_provider
    source_lang = settings.translate_source_lang or "auto"
    _check_cancelled(cancelled)

    ocr_result = cached_ocr
    ocr_error: Exception | None = None
    if ocr_result is None:
        try:
            ocr_result = ocr_fn(image, source_lang)
        except Exception as exc:
            ocr_error = exc
            ocr_result = OcrResult(lines=())
    _check_cancelled(cancelled)

    paragraphs = located_ocr_paragraphs(ocr_result)
    source_texts = [paragraph.text for paragraph in paragraphs]
    use_ai_vision = provider in ("ai", "local") and settings.ai_use_vision

    if not source_texts and not use_ai_vision:
        if ocr_error is not None:
            raise RuntimeError(str(ocr_error)) from ocr_error
        raise RuntimeError("未在截图中识别到文字。若包含特殊艺术字或小语种，可启用 AI 大模型「多模态视觉直译」。")

    sample_text = "\n".join(source_texts)
    effective_target = resolve_effective_target_lang(
        sample_text,
        source_lang,
        settings.translate_target_lang or "zh-CHS",
        settings.translate_fallback_lang or "en",
        enable_fallback=bool(getattr(settings, "translate_enable_fallback", True)),
    )

    network_proxy = getattr(settings, "network_proxy", "")

    def outcome_for(blocks):
        return TranslationOutcome(
            provider=provider,
            engine_label=engine_label,
            source_lang=source_lang,
            target_lang=effective_target,
            blocks=tuple(blocks),
            elapsed_ms=round((time.perf_counter() - started) * 1000.0, 1),
        )

    def positioned_block(index, translation):
        paragraph = paragraphs[index]
        return TranslatedBlock(paragraph.text, translation, paragraph.rect, paragraph.line_height)

    if provider in ("ai", "local"):
        ai = AiLlmTranslator(
            base_url="http://127.0.0.1:11434/v1" if provider == "local" else settings.ai_api_base_url,
            api_key="" if provider == "local" else settings.ai_api_key,
            model=settings.local_model if provider == "local" else settings.ai_model,
            http_open=http_open,
            network_proxy=network_proxy,
        )
        engine_label = f"本地 · {settings.local_model}" if provider == "local" else f"AI · {settings.ai_model.strip()}"
        partial = []

        def publish(block):
            if block.translation:
                partial.append(block)
                on_progress(outcome_for(partial), ocr_result)

        def report_block(_index, source, translated):
            publish(TranslatedBlock(source, translated))

        def report_row(index, translated):
            publish(positioned_block(index, translated))

        on_row = report_row if on_progress is not None else None
        if use_ai_vision:
            # Preserve local vision-only compatibility for already small images.
            if (
                provider == "local" and not paragraphs
                and max(image.width(), image.height()) <= _VISION_MAX_SIDE
            ):
                image_bytes = encode_qimage_png_bytes(image)
            else:
                image_bytes = _vision_image(image)
            source_texts, translations = ai.translate_image_vision(
                image_bytes,
                source_lang=source_lang,
                target_lang=effective_target,
                ocr_lines=source_texts,
                on_row=on_row,
                on_block=report_block if on_progress is not None else None,
                cancelled=cancelled,
            )
        else:
            translations = ai.translate_lines(
                source_texts, source_lang=source_lang, target_lang=effective_target,
                on_row=on_row, cancelled=cancelled,
            )
    elif provider == "baidu":
        baidu = BaiduTranslator(
            app_id=getattr(settings, "baidu_app_id", ""),
            app_secret=getattr(settings, "baidu_app_secret", ""),
            http_open=make_proxy_http_open(network_proxy) if http_open is _default_http_open else http_open,
        )
        engine_label = "百度翻译 API"
        translations = baidu.translate_lines(
            source_texts, source_lang=source_lang, target_lang=effective_target,
        )
    else:
        youdao = YoudaoTranslator(
            use_custom_key=settings.youdao_use_custom_key,
            app_key=settings.youdao_app_key,
            app_secret=settings.youdao_app_secret,
            http_open=make_proxy_http_open(network_proxy) if http_open is _default_http_open else http_open,
        )
        engine_label = "有道翻译 API"
        translations = youdao.translate_lines(
            source_texts, source_lang=source_lang, target_lang=effective_target,
        )

    _check_cancelled(cancelled)
    if paragraphs:
        blocks = tuple(positioned_block(index, translation) for index, translation in enumerate(translations))
    else:
        blocks = tuple(TranslatedBlock(source, translation) for source, translation in zip(source_texts, translations))
    return outcome_for(blocks), ocr_result


def verify_translation_service(
    settings: Settings,
    *,
    http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
) -> tuple[str, float]:
    """Verify connectivity & credentials for the selected translation provider (REA 0x140053110 Verification)."""
    started = time.perf_counter()
    probe = ["Hello, PixelPin!"]
    network_proxy = getattr(settings, "network_proxy", "")
    if settings.translate_provider in ("ai", "local"):
        local = settings.translate_provider == "local"
        ai = AiLlmTranslator(
            base_url="http://127.0.0.1:11434/v1" if local else settings.ai_api_base_url,
            api_key="" if local else settings.ai_api_key,
            model=settings.local_model if local else settings.ai_model,
            http_open=http_open,
            timeout=18.0,
            network_proxy=network_proxy,
        )
        out = ai.translate_lines(probe, source_lang="en", target_lang="zh-CHS")
    elif settings.translate_provider == "baidu":
        bd = BaiduTranslator(
            app_id=getattr(settings, "baidu_app_id", ""),
            app_secret=getattr(settings, "baidu_app_secret", ""),
            http_open=make_proxy_http_open(network_proxy) if http_open is _default_http_open else http_open,
            timeout=10.0,
        )
        out = bd.translate_lines(probe, source_lang="en", target_lang="zh-CHS")
    else:
        yd = YoudaoTranslator(
            use_custom_key=settings.youdao_use_custom_key,
            app_key=settings.youdao_app_key,
            app_secret=settings.youdao_app_secret,
            http_open=make_proxy_http_open(network_proxy) if http_open is _default_http_open else http_open,
            timeout=10.0,
        )
        out = yd.translate_lines(probe, source_lang="en", target_lang="zh-CHS")
    elapsed_ms = round((time.perf_counter() - started) * 1000.0, 1)
    sample = out[0] if out else ""
    if not sample.strip():
        raise RuntimeError("接口返回了空译文，请检查模型或服务状态")
    return sample.strip(), elapsed_ms


class _TranslateJobWorker(QObject):
    finished = Signal(int, object, object)
    progressed = Signal(int, object, object)
    failed = Signal(int, str)

    @Slot(int, object, object, object, object)
    def run_job(
        self, request_id: int, image: QImage, settings: Settings,
        cached_ocr: object, cancel_event: Event | None = None,
    ) -> None:
        thread = QThread.currentThread()

        def cancelled():
            return thread.isInterruptionRequested() or (
                cancel_event is not None and cancel_event.is_set()
            )

        if cancelled():
            return
        try:
            outcome, ocr_res = translate_screenshot(
                image,
                settings,
                cached_ocr=cached_ocr if isinstance(cached_ocr, OcrResult) else None,
                on_progress=lambda current, ocr: self.progressed.emit(request_id, current, ocr),
                cancelled=cancelled,
            )
            if not cancelled():
                self.finished.emit(request_id, outcome, ocr_res)
        except _CancelledTranslation:
            return
        except Exception as exc:
            if cancelled():
                return
            message = redact_translation_error(str(exc), settings)
            log.warning("Screenshot translation failed: %s", message)
            self.failed.emit(request_id, message)

    verified = Signal(int, str, float)

    @Slot(int, object)
    def verify(self, request_id, settings):
        if QThread.currentThread().isInterruptionRequested():
            return
        try:
            sample, elapsed = verify_translation_service(settings)
            self.verified.emit(request_id, sample, elapsed)
        except Exception as exc:
            message = redact_translation_error(str(exc), settings)
            log.warning("Translation connectivity probe failed: %s", message)
            self.failed.emit(request_id, message)


class AsyncTranslateRunner(QObject):
    """Non-blocking QThread manager for screenshot OCR + translation jobs."""

    completed = Signal(int, object, object)
    progressed = Signal(int, object, object)
    failed = Signal(int, str)
    _dispatch = Signal(int, object, object, object, object)
    _verify = Signal(int, object)
    verified = Signal(int, str, float)
    stopped = Signal()

    def __init__(self, parent: QObject | None = None) -> None:
        super().__init__(parent)
        self._seq = 0
        self._accepting = True
        self._cancel_event = Event()
        self._thread = QThread(self)
        self._worker = _TranslateJobWorker()
        self._worker.moveToThread(self._thread)
        self._dispatch.connect(self._worker.run_job)
        self._worker.finished.connect(self.completed)
        self._worker.progressed.connect(self.progressed)
        self._worker.failed.connect(self.failed)
        self._verify.connect(self._worker.verify)
        self._worker.verified.connect(self.verified)
        self._thread.finished.connect(self._worker.deleteLater)
        self._thread.finished.connect(self._finished)
        _ACTIVE_RUNNERS.add(self)
        self._thread.start()

    def start(self, image: QImage, settings: Settings, cached_ocr: OcrResult | None = None) -> int:
        if not self._accepting:
            raise RuntimeError("翻译任务已关闭")
        self.cancel()
        self._cancel_event = Event()
        self._seq += 1
        self._dispatch.emit(
            self._seq, image.copy(), replace(settings), cached_ocr, self._cancel_event,
        )
        return self._seq

    def verify(self, settings):
        if not self._accepting:
            raise RuntimeError("验证任务已关闭")
        self._seq += 1
        self._verify.emit(self._seq, replace(settings))
        return self._seq

    def _finished(self):
        _ACTIVE_RUNNERS.discard(self)
        self.stopped.emit()
        self.deleteLater()

    def cancel(self):
        self._cancel_event.set()

    def shutdown(self, wait=False) -> None:
        self._accepting = False
        self.cancel()
        if self._thread.isRunning():
            self._thread.requestInterruption()
            self._thread.quit()
            if wait:
                # OCR + HTTP have finite deadlines. Normal UI close is asynchronous.
                self._thread.wait()


_ACTIVE_RUNNERS = set()


def translation_workers_running():
    return any(runner._thread.isRunning() for runner in tuple(_ACTIVE_RUNNERS))


def shutdown_translation_workers(wait=False):
    for runner in tuple(_ACTIVE_RUNNERS):
        runner.shutdown(wait=wait)


def redact_translation_error(message, settings):
    proxy_pwd = parse_network_proxy(getattr(settings, "network_proxy", "")).password
    for secret in (
        settings.ai_api_key,
        settings.youdao_app_secret,
        settings.youdao_app_key,
        getattr(settings, "baidu_app_secret", ""),
        getattr(settings, "baidu_app_id", ""),
        proxy_pwd,
    ):
        if secret:
            message = message.replace(secret, "[已隐藏]")
    return message[:600]
