"""Physical desktop geometry. Rectangles use exclusive right/bottom edges."""
from dataclasses import dataclass
import math


@dataclass(frozen=True)
class PixelRect:
    x: int
    y: int
    width: int
    height: int

    def __post_init__(self):
        if self.width <= 0 or self.height <= 0:
            raise ValueError("A pixel rectangle must have positive dimensions")

    @property
    def right(self):
        return self.x + self.width

    @property
    def bottom(self):
        return self.y + self.height

    def contains(self, point):
        return self.x <= point[0] < self.right and self.y <= point[1] < self.bottom

    def intersection(self, other):
        x, y = max(self.x, other.x), max(self.y, other.y)
        right, bottom = min(self.right, other.right), min(self.bottom, other.bottom)
        return PixelRect(x, y, right - x, bottom - y) if right > x and bottom > y else None

    @classmethod
    def from_drag(cls, start, end):
        # Cursor coordinates identify pixels. Include both endpoint pixels, then
        # convert to exclusive right/bottom edges so the last screen row is usable.
        return cls(min(start[0], end[0]), min(start[1], end[1]),
                   abs(end[0] - start[0]) + 1, abs(end[1] - start[1]) + 1)

    @classmethod
    def union(cls, rectangles):
        rectangles = list(rectangles)
        if not rectangles:
            raise ValueError("No displays found")
        x, y = min(r.x for r in rectangles), min(r.y for r in rectangles)
        return cls(x, y, max(r.right for r in rectangles) - x,
                   max(r.bottom for r in rectangles) - y)


@dataclass(frozen=True)
class ScreenMapping:
    name: str
    physical: PixelRect
    logical: PixelRect
    dpr: float
    label: str = ""

    def physical_to_local(self, x, y):
        return ((x - self.physical.x) * self.logical.width / self.physical.width,
                (y - self.physical.y) * self.logical.height / self.physical.height)

    def local_to_physical(self, x, y):
        return (self.physical.x + math.floor(x * self.physical.width / self.logical.width),
                self.physical.y + math.floor(y * self.physical.height / self.logical.height))

    def local_rect(self, rect):
        x, y = self.physical_to_local(rect.x, rect.y)
        right, bottom = self.physical_to_local(rect.right, rect.bottom)
        return x, y, right - x, bottom - y
