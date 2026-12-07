"""Bounded, process-local caches for screenshot OCR and validated AI translations."""
from __future__ import annotations

from collections import OrderedDict
from threading import Lock
from typing import Generic, TypeVar

T = TypeVar("T")


class TranslationMemory(Generic[T]):
    def __init__(self, max_entries: int, byte_budget: int):
        self._entries: OrderedDict[bytes, tuple[T, int]] = OrderedDict()
        self._bytes = 0
        self._max_entries = max_entries
        self._byte_budget = byte_budget
        self._lock = Lock()

    def get(self, key: bytes) -> T | None:
        with self._lock:
            entry = self._entries.get(key)
            if entry is None:
                return None
            self._entries.move_to_end(key)
            return entry[0]

    def store(self, key: bytes, value: T, size: int) -> None:
        if size > self._byte_budget:
            return
        with self._lock:
            previous = self._entries.pop(key, None)
            if previous is not None:
                self._bytes -= previous[1]
            self._entries[key] = (value, size)
            self._bytes += size
            while self._bytes > self._byte_budget or len(self._entries) > self._max_entries:
                _, (_, evicted) = self._entries.popitem(last=False)
                self._bytes -= evicted
