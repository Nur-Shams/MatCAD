"""Frameless startup splash screen for MatCAD (Qt 6.10.3)."""

from __future__ import annotations

import sys
from pathlib import Path

from PySide6.QtCore import QRect, QRectF, Qt
from PySide6.QtGui import (
    QColor,
    QFont,
    QLinearGradient,
    QPainter,
    QPainterPath,
    QPen,
    QPixmap,
)
from PySide6.QtWidgets import QApplication, QWidget


def resolve_splash_image() -> Path | None:
    """Locates splash.png in dev checkouts and frozen PyInstaller bundles."""
    candidates: list[Path] = []
    meipass = getattr(sys, "_MEIPASS", None)
    if meipass:
        candidates.extend([
            Path(meipass) / "matcad" / "assets" / "splash.png",
            Path(meipass) / "assets" / "splash.png",
        ])
    if getattr(sys, "frozen", False):
        exe_dir = Path(sys.executable).resolve().parent
        candidates.extend([
            exe_dir / "matcad" / "assets" / "splash.png",
            exe_dir / "assets" / "splash.png",
        ])
    here = Path(__file__).resolve().parent
    candidates.append(here / "assets" / "splash.png")
    for p in candidates:
        if p.is_file():
            return p
    return None


class MatCadSplashScreen(QWidget):
    """High-craft frameless DCC splash screen with live stage progress."""

    def __init__(self, version: str = "0.2.1") -> None:
        super().__init__(
            None,
            Qt.WindowType.SplashScreen
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.setFixedSize(760, 428)

        self._version = version
        self._progress: float = 0.0
        self._stage_text: str = "Starting MatCAD Studio..."

        img_path = resolve_splash_image()
        self._pixmap = QPixmap(str(img_path)) if img_path else QPixmap()

        screen = QApplication.primaryScreen()
        if screen is not None:
            geo = screen.availableGeometry()
            self.move(
                geo.x() + (geo.width() - self.width()) // 2,
                geo.y() + (geo.height() - self.height()) // 2,
            )

    def set_progress(self, fraction: float, stage_text: str) -> None:
        self._progress = max(0.0, min(1.0, float(fraction)))
        self._stage_text = stage_text
        self.repaint()
        app = QApplication.instance()
        if app is not None:
            app.processEvents()

    def paintEvent(self, _event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
        painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)

        rect = QRectF(0.5, 0.5, self.width() - 1.0, self.height() - 1.0)
        clip = QPainterPath()
        clip.addRoundedRect(rect, 8.0, 8.0)
        painter.setClipPath(clip)

        # Background artwork or sleek studio fallback gradient
        if not self._pixmap.isNull():
            scaled = self._pixmap.scaled(
                self.size(),
                Qt.AspectRatioMode.KeepAspectRatioByExpanding,
                Qt.TransformationMode.SmoothTransformation,
            )
            sx = max((scaled.width() - self.width()) // 2, 0)
            sy = max((scaled.height() - self.height()) // 2, 0)
            painter.drawPixmap(0, 0, scaled, sx, sy, self.width(), self.height())
        else:
            bg = QLinearGradient(0, 0, self.width(), self.height())
            bg.setColorAt(0.0, QColor(24, 28, 36))
            bg.setColorAt(1.0, QColor(14, 16, 22))
            painter.fillRect(self.rect(), bg)

        # Top subtle vignette for crisp badge readability
        top_grad = QLinearGradient(0, 0, 0, 96)
        top_grad.setColorAt(0.0, QColor(12, 14, 18, 195))
        top_grad.setColorAt(1.0, QColor(12, 14, 18, 0))
        painter.fillRect(QRect(0, 0, self.width(), 96), top_grad)

        # Bottom cinematic scrim for typography & progress bar
        bot_grad = QLinearGradient(0, self.height() - 175, 0, self.height())
        bot_grad.setColorAt(0.0, QColor(12, 14, 18, 0))
        bot_grad.setColorAt(0.42, QColor(14, 16, 21, 185))
        bot_grad.setColorAt(1.0, QColor(12, 14, 18, 244))
        painter.fillRect(QRect(0, self.height() - 175, self.width(), 175), bot_grad)

        # Top-left Studio Build Badge
        badge_font = QFont("Segoe UI", 8)
        badge_font.setBold(True)
        badge_font.setLetterSpacing(QFont.SpacingType.AbsoluteSpacing, 1.0)
        painter.setFont(badge_font)
        badge_text = f"MODO / MAYA STUDIO  •  v{self._version}"
        bm = painter.fontMetrics()
        bw = bm.horizontalAdvance(badge_text) + 18
        badge_rect = QRectF(24, 20, bw, 22)
        painter.setPen(QPen(QColor(92, 184, 255, 190), 1.0))
        painter.setBrush(QColor(18, 20, 26, 185))
        painter.drawRoundedRect(badge_rect, 3.0, 3.0)
        painter.setPen(QColor(148, 208, 250))
        painter.drawText(badge_rect, Qt.AlignmentFlag.AlignCenter, badge_text)

        # Top-right Engine Pill
        eng_text = "C++20  |  QT 6.10.3  |  VULKAN 1.3 & DX12"
        ew = bm.horizontalAdvance(eng_text) + 18
        eng_rect = QRectF(self.width() - ew - 24, 20, ew, 22)
        painter.setPen(QPen(QColor(96, 138, 178, 160), 1.0))
        painter.setBrush(QColor(18, 22, 30, 175))
        painter.drawRoundedRect(eng_rect, 3.0, 3.0)
        painter.setPen(QColor(184, 206, 228))
        painter.drawText(eng_rect, Qt.AlignmentFlag.AlignCenter, eng_text)

        # Hero Brand Title
        title_font = QFont("Segoe UI", 28)
        title_font.setBold(True)
        painter.setFont(title_font)
        painter.setPen(QColor(245, 247, 250))
        painter.drawText(26, self.height() - 88, "MatCAD")

        # Sky-blue accent dot next to title
        tm = painter.fontMetrics()
        dot_x = 26 + tm.horizontalAdvance("MatCAD") + 6
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(92, 184, 255))
        painter.drawEllipse(QRectF(dot_x, self.height() - 99, 8, 8))

        # Subtitle
        sub_font = QFont("Segoe UI", 10)
        painter.setFont(sub_font)
        painter.setPen(QColor(188, 196, 210))
        painter.drawText(
            28,
            self.height() - 62,
            "Direct-Modeling 3D CAD Studio  —  DEVICE_LOCAL VRAM  •  Parallel BVH  •  Multi-Viewport",
        )

        # Stage status text & percentage
        st_font = QFont("JetBrains Mono", 8.5)
        painter.setFont(st_font)
        painter.setPen(QColor(214, 220, 230))
        painter.drawText(28, self.height() - 28, self._stage_text)

        pct_str = f"{int(round(self._progress * 100)):3d}%"
        painter.setPen(QColor(136, 198, 248))
        painter.drawText(
            QRect(self.width() - 90, self.height() - 42, 62, 18),
            Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter,
            pct_str,
        )

        # Sleek Progress Track & Sky-Blue Bar
        bar_y = self.height() - 14
        bar_h = 4
        bar_x = 28
        bar_w = self.width() - 56
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(46, 50, 60, 210))
        painter.drawRoundedRect(QRectF(bar_x, bar_y, bar_w, bar_h), 2.0, 2.0)

        fill_w = max(bar_w * self._progress, 6.0 if self._progress > 0 else 0.0)
        if fill_w > 0:
            bar_grad = QLinearGradient(bar_x, bar_y, bar_x + fill_w, bar_y)
            bar_grad.setColorAt(0.0, QColor(59, 109, 156))
            bar_grad.setColorAt(1.0, QColor(126, 196, 248))
            painter.setBrush(bar_grad)
            painter.drawRoundedRect(QRectF(bar_x, bar_y, fill_w, bar_h), 2.0, 2.0)

        # Crisp outer frame border
        painter.setClipping(False)
        painter.setPen(QPen(QColor(78, 86, 102, 210), 1.0))
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRoundedRect(rect, 8.0, 8.0)
        painter.end()
