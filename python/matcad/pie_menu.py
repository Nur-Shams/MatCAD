"""Foundry Modo Radial Pie Menu popup (Ctrl+Space) for MatCAD."""

from __future__ import annotations

import math
from typing import Callable

from PySide6.QtCore import QPoint, QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QFont, QKeyEvent, QMouseEvent, QPainter, QPen
from PySide6.QtWidgets import QDialog, QWidget


class ModoPieMenu(QDialog):
    """8-sector radial Pie Menu inspired by Foundry Modo (Ctrl+Space)."""

    def __init__(
        self,
        title: str,
        items: list[tuple[str, Callable[[], None]]],
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(
            parent,
            Qt.WindowType.Popup | Qt.WindowType.FramelessWindowHint,
        )
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.setFixedSize(310, 310)
        self.setMouseTracking(True)

        self._title = title
        self._items = list(items[:8])
        self._hovered = -1

    def show_at(self, global_pos: QPoint) -> None:
        self.move(global_pos.x() - self.width() // 2, global_pos.y() - self.height() // 2)
        self.show()

    def _sector_for_pos(self, pos: QPointF) -> int:
        cx, cy = self.width() * 0.5, self.height() * 0.5
        dx = pos.x() - cx
        dy = pos.y() - cy
        dist = math.hypot(dx, dy)
        if dist < 28.0 or not self._items:
            return -1
        # Angle starting at top (-pi/2) going clockwise
        ang = (math.atan2(dy, dx) + math.pi * 0.5) % (2.0 * math.pi)
        n = len(self._items)
        sector_w = (2.0 * math.pi) / n
        idx = int(((ang + sector_w * 0.5) % (2.0 * math.pi)) / sector_w)
        return min(max(idx, 0), n - 1)

    def mouseMoveEvent(self, event: QMouseEvent) -> None:
        idx = self._sector_for_pos(event.position())
        if idx != self._hovered:
            self._hovered = idx
            self.update()
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
        idx = self._sector_for_pos(event.position())
        self.accept()
        if 0 <= idx < len(self._items):
            self._items[idx][1]()

    def keyPressEvent(self, event: QKeyEvent) -> None:
        if event.key() in (Qt.Key.Key_Escape, Qt.Key.Key_Space):
            self.reject()
            return
        super().keyPressEvent(event)

    def paintEvent(self, _event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)

        cx, cy = self.width() * 0.5, self.height() * 0.5
        n = max(len(self._items), 1)
        radius = 104.0

        # Subtle radial backdrop halo
        painter.setPen(QPen(QColor(90, 98, 112, 160), 1.2))
        painter.setBrush(QColor(22, 24, 29, 215))
        painter.drawEllipse(QPointF(cx, cy), radius + 38.0, radius + 38.0)

        # Center hub
        painter.setPen(QPen(QColor(92, 184, 255, 220), 1.6))
        painter.setBrush(QColor(32, 34, 40, 240))
        painter.drawEllipse(QPointF(cx, cy), 30.0, 30.0)
        hub_font = QFont("Segoe UI", 8)
        hub_font.setBold(True)
        painter.setFont(hub_font)
        painter.setPen(QColor(235, 238, 244))
        painter.drawText(QRectF(cx - 28, cy - 12, 56, 24), Qt.AlignmentFlag.AlignCenter, self._title)

        item_font = QFont("Segoe UI", 9)
        item_font.setBold(True)
        painter.setFont(item_font)

        for i, (label, _cb) in enumerate(self._items):
            ang = -math.pi * 0.5 + (2.0 * math.pi * i) / n
            px = cx + math.cos(ang) * radius
            py = cy + math.sin(ang) * radius

            is_hot = i == self._hovered
            if is_hot:
                painter.setPen(QPen(QColor(92, 184, 255, 220), 2.0))
                painter.drawLine(QPointF(cx, cy), QPointF(px, py))

            bw, bh = 88.0, 24.0
            pill = QRectF(px - bw * 0.5, py - bh * 0.5, bw, bh)
            painter.setPen(QPen(QColor(126, 196, 248) if is_hot else QColor(78, 84, 96), 1.2))
            painter.setBrush(QColor(59, 109, 156, 235) if is_hot else QColor(42, 45, 53, 235))
            painter.drawRoundedRect(pill, 4.0, 4.0)
            painter.setPen(QColor(255, 255, 255) if is_hot else QColor(218, 222, 230))
            painter.drawText(pill, Qt.AlignmentFlag.AlignCenter, label)

        painter.end()
