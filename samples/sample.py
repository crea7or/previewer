"""Module docs
over two lines."""
from dataclasses import dataclass

LIMIT = 0x1F

@dataclass(frozen=True)
class Point:
    x: float = 1.5e-3
    name: str = r'raw\d'

    def scale(self, by: int) -> "Point":  # note
        return Point(self.x * by, f"{self.name}!")

match LIMIT:
    case 31:
        print(Point().scale(2), None, True)
