"""Crisp 2x-DPI vector icon generator & dropdown chevron asset helper for MatCAD."""

from __future__ import annotations

import math
import sys
from pathlib import Path

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QIcon, QImage, QPainter, QPainterPath, QPen, QPixmap, QPolygonF


def _icons_dir() -> Path:
    if getattr(sys, "frozen", False) and hasattr(sys, "_MEIPASS"):
        base = Path(sys._MEIPASS) / "matcad" / "assets" / "icons"
    else:
        base = Path(__file__).resolve().parent / "assets" / "icons"
    base.mkdir(parents=True, exist_ok=True)
    return base


def _render_chevron_png(path: Path, color_hex: str, size: int = 18, flip_up: bool = False) -> None:
    img = QImage(size, size, QImage.Format.Format_ARGB32_Premultiplied)
    img.fill(Qt.GlobalColor.transparent)
    p = QPainter(img)
    p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    pen = QPen(QColor(color_hex), 2.3, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
    p.setPen(pen)
    cx = size * 0.5
    cy = size * 0.50
    dx = size * 0.27
    dy = size * 0.16
    if flip_up:
        pts = [QPointF(cx - dx, cy + dy), QPointF(cx, cy - dy), QPointF(cx + dx, cy + dy)]
    else:
        pts = [QPointF(cx - dx, cy - dy), QPointF(cx, cy + dy), QPointF(cx + dx, cy - dy)]
    p.drawPolyline(QPolygonF(pts))
    p.end()
    img.save(str(path), "PNG")


def ensure_chevron_assets() -> tuple[Path, Path]:
    """Ensures crisp dropdown & spinbox chevron PNG assets exist for QSS arrow styling."""
    d = _icons_dir()
    light = d / "chevron_down_light.png"
    bright = d / "chevron_down_bright.png"
    up_light = d / "chevron_up_light.png"
    up_bright = d / "chevron_up_bright.png"
    if not light.exists():
        _render_chevron_png(light, "#cfd5df", flip_up=False)
    if not bright.exists():
        _render_chevron_png(bright, "#ffffff", flip_up=False)
    if not up_light.exists():
        _render_chevron_png(up_light, "#cfd5df", flip_up=True)
    if not up_bright.exists():
        _render_chevron_png(up_bright, "#ffffff", flip_up=True)
    return light, bright


def _draw_icon_pixmap(name: str, color: str, accent: str, size: int) -> QPixmap:
    """Draws a razor-sharp 2x-DPI QPixmap in calm grayscale (with optional subtle active tint)."""
    s = max(12, int(size))
    scale = 2
    px = s * scale
    pix = QPixmap(px, px)
    pix.fill(Qt.GlobalColor.transparent)
    pix.setDevicePixelRatio(float(scale))

    p = QPainter(pix)
    p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    c = QColor(color)
    ac = QColor(accent)
    u = float(s)

    def _tone(lum_mul: float, alpha: int = 255) -> QColor:
        return QColor(
            min(255, int(c.red() * lum_mul)),
            min(255, int(c.green() * lum_mul)),
            min(255, int(c.blue() * lum_mul)),
            alpha,
        )

    if name == "mode_vertex":
        p.setPen(QPen(_tone(0.82, 120), 1.0))
        p.drawRect(QRectF(u * 0.22, u * 0.22, u * 0.56, u * 0.56))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(ac)
        for rx, ry in [(0.22, 0.22), (0.78, 0.22), (0.78, 0.78), (0.22, 0.78)]:
            p.drawEllipse(QPointF(u * rx, u * ry), u * 0.115, u * 0.115)

    elif name == "mode_edge":
        p.setPen(QPen(_tone(0.80, 95), 1.0))
        p.drawRect(QRectF(u * 0.22, u * 0.22, u * 0.56, u * 0.56))
        p.setPen(QPen(ac, 2.3, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.22, u * 0.22), QPointF(u * 0.78, u * 0.22))
        p.drawLine(QPointF(u * 0.22, u * 0.22), QPointF(u * 0.22, u * 0.78))
        p.setPen(QPen(c, 1.6, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.78, u * 0.22), QPointF(u * 0.78, u * 0.78))

    elif name == "mode_polygon":
        poly = QPolygonF([
            QPointF(u * 0.22, u * 0.28),
            QPointF(u * 0.78, u * 0.18),
            QPointF(u * 0.82, u * 0.72),
            QPointF(u * 0.26, u * 0.82),
        ])
        p.setPen(QPen(ac, 1.25, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        p.setBrush(QColor(c.red(), c.green(), c.blue(), 175))
        p.drawPolygon(poly)

    elif name == "mode_item":
        top = QPolygonF([
            QPointF(u * 0.50, u * 0.13),
            QPointF(u * 0.84, u * 0.31),
            QPointF(u * 0.50, u * 0.49),
            QPointF(u * 0.16, u * 0.31),
        ])
        left = QPolygonF([
            QPointF(u * 0.16, u * 0.31),
            QPointF(u * 0.50, u * 0.49),
            QPointF(u * 0.50, u * 0.86),
            QPointF(u * 0.16, u * 0.68),
        ])
        right = QPolygonF([
            QPointF(u * 0.84, u * 0.31),
            QPointF(u * 0.50, u * 0.49),
            QPointF(u * 0.50, u * 0.86),
            QPointF(u * 0.84, u * 0.68),
        ])
        p.setPen(QPen(ac, 0.95, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        p.setBrush(_tone(1.06, 225))
        p.drawPolygon(top)
        p.setBrush(_tone(0.80, 210))
        p.drawPolygon(left)
        p.setBrush(_tone(0.56, 200))
        p.drawPolygon(right)

    elif name == "gizmo_select":
        arrow = QPolygonF([
            QPointF(u * 0.24, u * 0.12),
            QPointF(u * 0.24, u * 0.82),
            QPointF(u * 0.42, u * 0.64),
            QPointF(u * 0.58, u * 0.88),
            QPointF(u * 0.68, u * 0.82),
            QPointF(u * 0.52, u * 0.58),
            QPointF(u * 0.78, u * 0.58),
        ])
        p.setPen(QPen(QColor("#1e2026"), 1.0))
        p.setBrush(ac)
        p.drawPolygon(arrow)

    elif name == "gizmo_move":
        cx, cy = u * 0.5, u * 0.5
        axes = [(0.34, 0.0, ac), (0.0, -0.34, _tone(0.92)), (-0.22, 0.22, _tone(0.74))]
        for dx, dy, col in axes:
            tx, ty = cx + u * dx, cy + u * dy
            p.setPen(QPen(col, 1.8, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
            p.drawLine(QPointF(cx, cy), QPointF(tx, ty))
            ang = math.atan2(ty - cy, tx - cx)
            a1 = QPointF(tx + math.cos(ang) * 2.1, ty + math.sin(ang) * 2.1)
            a2 = QPointF(tx - math.cos(ang - 0.58) * 3.8, ty - math.sin(ang - 0.58) * 3.8)
            a3 = QPointF(tx - math.cos(ang + 0.58) * 3.8, ty - math.sin(ang + 0.58) * 3.8)
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(col)
            p.drawPolygon(QPolygonF([a1, a2, a3]))
        p.setBrush(ac)
        p.drawEllipse(QPointF(cx, cy), u * 0.09, u * 0.09)

    elif name == "gizmo_rotate":
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(QPen(_tone(0.72), 1.4))
        p.drawEllipse(QRectF(u * 0.14, u * 0.14, u * 0.72, u * 0.72))
        p.setPen(QPen(_tone(0.92), 1.4))
        p.drawEllipse(QRectF(u * 0.14, u * 0.34, u * 0.72, u * 0.32))
        p.setPen(QPen(ac, 1.45))
        p.drawEllipse(QRectF(u * 0.34, u * 0.14, u * 0.32, u * 0.72))

    elif name == "gizmo_scale":
        cx, cy = u * 0.24, u * 0.76
        p.setPen(QPen(_tone(0.92), 1.6))
        p.drawLine(QPointF(cx, cy), QPointF(cx, u * 0.22))
        p.setPen(QPen(ac, 1.6))
        p.drawLine(QPointF(cx, cy), QPointF(u * 0.78, cy))
        p.setPen(QPen(_tone(0.74), 1.5))
        p.drawLine(QPointF(cx, cy), QPointF(u * 0.68, u * 0.32))
        p.setPen(QPen(QColor("#1e2026"), 0.8))
        p.setBrush(_tone(0.92))
        p.drawRect(QRectF(cx - 2.0, u * 0.14, 4.0, 4.0))
        p.setBrush(ac)
        p.drawRect(QRectF(u * 0.74, cy - 2.0, 4.0, 4.0))
        p.setBrush(_tone(0.76))
        p.drawRect(QRectF(u * 0.61, u * 0.24, 4.0, 4.0))
        p.setBrush(ac)
        p.drawRect(QRectF(cx - 2.2, cy - 2.2, 4.4, 4.4))

    elif name == "gizmo_combined":
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(QPen(_tone(0.76), 1.3))
        p.drawEllipse(QRectF(u * 0.20, u * 0.20, u * 0.60, u * 0.60))
        p.setPen(QPen(ac, 1.6, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.50, u * 0.50), QPointF(u * 0.87, u * 0.50))
        p.setPen(QPen(_tone(0.94), 1.6, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.50, u * 0.50), QPointF(u * 0.50, u * 0.13))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(ac)
        p.drawPolygon(QPolygonF([QPointF(u * 0.92, u * 0.50), QPointF(u * 0.77, u * 0.40), QPointF(u * 0.77, u * 0.60)]))
        p.setBrush(_tone(0.94))
        p.drawRect(QRectF(u * 0.42, u * 0.08, 0.16 * u, 0.16 * u))
        p.setBrush(ac)
        p.drawEllipse(QPointF(u * 0.50, u * 0.50), u * 0.10, u * 0.10)

    elif name == "gizmo_element":
        p.setPen(QPen(c, 1.3))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 175))
        p.drawEllipse(QPointF(u * 0.34, u * 0.64), u * 0.16, u * 0.16)
        p.setPen(QPen(ac, 1.5, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.45, u * 0.53), QPointF(u * 0.80, u * 0.20))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(ac)
        p.drawPolygon(QPolygonF([QPointF(u * 0.84, u * 0.16), QPointF(u * 0.66, u * 0.21), QPointF(u * 0.79, u * 0.34)]))

    elif name == "vp_single":
        p.setPen(QPen(ac, 1.25))
        p.setBrush(QColor(c.red(), c.green(), c.blue(), 42))
        p.drawRect(QRectF(u * 0.15, u * 0.18, u * 0.70, u * 0.64))

    elif name == "vp_dual":
        p.setPen(QPen(ac, 1.2))
        p.setBrush(QColor(c.red(), c.green(), c.blue(), 38))
        p.drawRect(QRectF(u * 0.14, u * 0.18, u * 0.33, u * 0.64))
        p.drawRect(QRectF(u * 0.53, u * 0.18, u * 0.33, u * 0.64))

    elif name == "vp_quad":
        p.setPen(QPen(ac, 1.15))
        p.setBrush(QColor(c.red(), c.green(), c.blue(), 38))
        p.drawRect(QRectF(u * 0.14, u * 0.16, u * 0.33, u * 0.31))
        p.drawRect(QRectF(u * 0.53, u * 0.16, u * 0.33, u * 0.31))
        p.drawRect(QRectF(u * 0.14, u * 0.53, u * 0.33, u * 0.31))
        p.drawRect(QRectF(u * 0.53, u * 0.53, u * 0.33, u * 0.31))

    elif name == "vp_settings":
        cx, cy = u * 0.50, u * 0.50
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(c)
        path = QPainterPath()
        teeth = 8
        r_out, r_in = u * 0.42, u * 0.29
        for i in range(teeth * 2):
            ang = math.pi * i / teeth
            r = r_out if (i % 2 == 0) else r_in
            pt = QPointF(cx + math.cos(ang) * r, cy + math.sin(ang) * r)
            if i == 0:
                path.moveTo(pt)
            else:
                path.lineTo(pt)
        path.closeSubpath()
        hole = QPainterPath()
        hole.addEllipse(QPointF(cx, cy), u * 0.14, u * 0.14)
        p.drawPath(path.subtracted(hole))

    elif name == "vp_grid":
        # Crisp 3x3 orthographic grid icon (outer frame + inner crossbars)
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(QPen(ac, 1.25))
        p.drawRect(QRectF(u * 0.16, u * 0.16, u * 0.68, u * 0.68))
        p.setPen(QPen(QColor(ac.red(), ac.green(), ac.blue(), 190), 1.0))
        p.drawLine(QPointF(u * 0.39, u * 0.17), QPointF(u * 0.39, u * 0.83))
        p.drawLine(QPointF(u * 0.61, u * 0.17), QPointF(u * 0.61, u * 0.83))
        p.drawLine(QPointF(u * 0.17, u * 0.39), QPointF(u * 0.83, u * 0.39))
        p.drawLine(QPointF(u * 0.17, u * 0.61), QPointF(u * 0.83, u * 0.61))

    elif name == "vp_fit":
        # Frame-all / focus viewfinder brackets around a centered subject box
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(QPen(ac, 1.35, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        b = u * 0.16
        e = u * 0.84
        arm = u * 0.20
        # Top-left
        p.drawPolyline(QPolygonF([QPointF(b, b + arm), QPointF(b, b), QPointF(b + arm, b)]))
        # Top-right
        p.drawPolyline(QPolygonF([QPointF(e - arm, b), QPointF(e, b), QPointF(e, b + arm)]))
        # Bottom-right
        p.drawPolyline(QPolygonF([QPointF(e, e - arm), QPointF(e, e), QPointF(e - arm, e)]))
        # Bottom-left
        p.drawPolyline(QPolygonF([QPointF(b + arm, e), QPointF(b, e), QPointF(b, e - arm)]))
        # Centered subject square
        p.setPen(QPen(ac, 1.1))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 65))
        p.drawRect(QRectF(u * 0.38, u * 0.38, u * 0.24, u * 0.24))

    elif name == "win_min":
        p.setPen(QPen(c, 1.5, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.24, u * 0.54), QPointF(u * 0.76, u * 0.54))

    elif name == "win_max":
        p.setPen(QPen(c, 1.35))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRect(QRectF(u * 0.24, u * 0.24, u * 0.52, u * 0.52))

    elif name == "win_restore":
        p.setPen(QPen(c, 1.25))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRect(QRectF(u * 0.34, u * 0.20, u * 0.44, u * 0.44))
        p.setBrush(QColor("#242427"))
        p.drawRect(QRectF(u * 0.22, u * 0.34, u * 0.44, u * 0.44))

    elif name == "win_close":
        p.setPen(QPen(c, 1.55, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.26, u * 0.26), QPointF(u * 0.74, u * 0.74))
        p.drawLine(QPointF(u * 0.74, u * 0.26), QPointF(u * 0.26, u * 0.74))

    elif name == "app_logo":
        p.setPen(QPen(QColor("#6ba7d8"), 1.1))
        p.setBrush(QColor("#2b3038"))
        p.drawRoundedRect(QRectF(u * 0.08, u * 0.08, u * 0.84, u * 0.84), u * 0.20, u * 0.20)
        hex_poly = QPolygonF([
            QPointF(u * 0.50, u * 0.21),
            QPointF(u * 0.75, u * 0.35),
            QPointF(u * 0.75, u * 0.65),
            QPointF(u * 0.50, u * 0.79),
            QPointF(u * 0.25, u * 0.65),
            QPointF(u * 0.25, u * 0.35),
        ])
        p.setPen(QPen(QColor("#dce2ec"), 1.25))
        p.setBrush(QColor("#3c434f"))
        p.drawPolygon(hex_poly)

    # === 10 Blender-Style Vertical Tool Rail Icons ===
    elif name == "tab_basic":
        # Isometric cube primitive
        top = QPolygonF([QPointF(u*0.50, u*0.14), QPointF(u*0.84, u*0.32), QPointF(u*0.50, u*0.50), QPointF(u*0.16, u*0.32)])
        left = QPolygonF([QPointF(u*0.16, u*0.32), QPointF(u*0.50, u*0.50), QPointF(u*0.50, u*0.86), QPointF(u*0.16, u*0.68)])
        right = QPolygonF([QPointF(u*0.84, u*0.32), QPointF(u*0.50, u*0.50), QPointF(u*0.50, u*0.86), QPointF(u*0.84, u*0.68)])
        p.setPen(QPen(ac, 1.15, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 60))
        p.drawPolygon(top)
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 25))
        p.drawPolygon(left)
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawPolygon(right)

    elif name == "tab_mesh_edit":
        # Blender-style angled wrench icon
        p.setPen(QPen(ac, 2.2, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.22, u * 0.78), QPointF(u * 0.62, u * 0.38))
        head = QPainterPath()
        head.addEllipse(QPointF(u * 0.68, u * 0.32), u * 0.20, u * 0.20)
        notch = QPainterPath()
        notch.addPolygon(QPolygonF([
            QPointF(u * 0.64, u * 0.36),
            QPointF(u * 0.88, u * 0.10),
            QPointF(u * 0.96, u * 0.24),
            QPointF(u * 0.74, u * 0.44),
        ]))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(ac)
        p.drawPath(head.subtracted(notch))

    elif name == "tab_vertex":
        # Triangle/node loop with prominent corner vertices
        pts = [QPointF(u * 0.50, u * 0.20), QPointF(u * 0.82, u * 0.74), QPointF(u * 0.18, u * 0.74)]
        p.setPen(QPen(QColor(ac.red(), ac.green(), ac.blue(), 170), 1.3))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawPolygon(QPolygonF(pts))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(ac)
        for pt in pts:
            p.drawEllipse(pt, u * 0.12, u * 0.12)
        p.drawEllipse(QPointF(u * 0.50, u * 0.54), u * 0.08, u * 0.08)

    elif name == "tab_edge":
        # Wireframe quad with bold diagonal/top highlighted edge
        p.setPen(QPen(QColor(ac.red(), ac.green(), ac.blue(), 110), 1.0))
        p.drawRect(QRectF(u * 0.18, u * 0.18, u * 0.64, u * 0.64))
        p.setPen(QPen(ac, 2.4, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.18, u * 0.82), QPointF(u * 0.82, u * 0.18))

    elif name == "tab_polygon":
        # Shaded quad face with inner inset ring
        p.setPen(QPen(ac, 1.3))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 85))
        p.drawRect(QRectF(u * 0.16, u * 0.18, u * 0.68, u * 0.64))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 145))
        p.drawRect(QRectF(u * 0.32, u * 0.34, u * 0.36, u * 0.32))

    elif name == "tab_duplicate":
        # Two overlapping squares (clone/instance)
        p.setPen(QPen(QColor(ac.red(), ac.green(), ac.blue(), 145), 1.25))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRect(QRectF(u * 0.14, u * 0.14, u * 0.48, u * 0.48))
        p.setPen(QPen(ac, 1.35))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 65))
        p.drawRect(QRectF(u * 0.38, u * 0.38, u * 0.48, u * 0.48))

    elif name == "tab_deform":
        # Curved/bent lattice cage bars
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(QPen(ac, 1.35, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        for dx in (0.0, 0.24, 0.48):
            path = QPainterPath()
            path.moveTo(u * (0.20 + dx), u * 0.84)
            path.quadTo(u * (0.42 + dx), u * 0.50, u * (0.18 + dx), u * 0.16)
            p.drawPath(path)
        p.drawLine(QPointF(u * 0.18, u * 0.16), QPointF(u * 0.66, u * 0.16))
        p.drawLine(QPointF(u * 0.20, u * 0.84), QPointF(u * 0.68, u * 0.84))

    elif name == "tab_sculpt":
        # Sculpted dome + brush tip arc
        dome = QPainterPath()
        dome.moveTo(u * 0.14, u * 0.78)
        dome.cubicTo(u * 0.24, u * 0.22, u * 0.76, u * 0.22, u * 0.86, u * 0.78)
        dome.closeSubpath()
        p.setPen(QPen(ac, 1.3))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 80))
        p.drawPath(dome)
        p.setPen(QPen(ac, 1.6, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.50, u * 0.12), QPointF(u * 0.50, u * 0.36))

    elif name == "tab_uv":
        # 2x2 UV checkerboard grid inside border
        p.setPen(QPen(ac, 1.25))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRect(QRectF(u * 0.16, u * 0.16, u * 0.68, u * 0.68))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(ac)
        p.drawRect(QRectF(u * 0.16, u * 0.16, u * 0.34, u * 0.34))
        p.drawRect(QRectF(u * 0.50, u * 0.50, u * 0.34, u * 0.34))

    elif name == "tab_snaps":
        # U-shaped horseshoe magnet
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(QPen(ac, 2.2, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        path = QPainterPath()
        path.moveTo(u * 0.24, u * 0.24)
        path.lineTo(u * 0.24, u * 0.54)
        path.arcTo(QRectF(u * 0.24, u * 0.28, u * 0.52, u * 0.52), 180.0, 180.0)
        path.lineTo(u * 0.76, u * 0.24)
        p.drawPath(path)
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 190))
        p.drawRect(QRectF(u * 0.16, u * 0.16, u * 0.16, u * 0.13))
        p.drawRect(QRectF(u * 0.68, u * 0.16, u * 0.16, u * 0.13))

    elif name == "outliner_scene":
        # Tray/box representing Scene Collection root
        p.setPen(QPen(ac, 1.35))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRoundedRect(QRectF(u * 0.14, u * 0.24, u * 0.72, u * 0.56), u * 0.08, u * 0.08)
        p.setPen(QPen(ac, 1.25))
        p.drawLine(QPointF(u * 0.14, u * 0.44), QPointF(u * 0.86, u * 0.44))
        p.drawLine(QPointF(u * 0.34, u * 0.60), QPointF(u * 0.66, u * 0.60))

    elif name == "outliner_collection":
        # Clean archive/collection box icon
        p.setPen(QPen(ac, 1.3))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 45))
        path = QPainterPath()
        path.moveTo(u * 0.14, u * 0.36)
        path.lineTo(u * 0.24, u * 0.22)
        path.lineTo(u * 0.76, u * 0.22)
        path.lineTo(u * 0.86, u * 0.36)
        path.lineTo(u * 0.86, u * 0.78)
        path.lineTo(u * 0.14, u * 0.78)
        path.closeSubpath()
        p.drawPath(path)
        p.drawLine(QPointF(u * 0.14, u * 0.38), QPointF(u * 0.86, u * 0.38))
        p.drawLine(QPointF(u * 0.38, u * 0.56), QPointF(u * 0.62, u * 0.56))

    elif name == "outliner_mesh":
        # Triangle mesh icon with subtle sky-blue/muted green vertex markers
        tri = QPainterPath()
        tri.moveTo(u * 0.50, u * 0.16)
        tri.lineTo(u * 0.84, u * 0.76)
        tri.lineTo(u * 0.16, u * 0.76)
        tri.closeSubpath()
        p.setPen(QPen(ac, 1.35))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 38))
        p.drawPath(tri)
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(ac)
        for vx, vy in ((0.50, 0.16), (0.84, 0.76), (0.16, 0.76)):
            p.drawEllipse(QPointF(u * vx, u * vy), u * 0.085, u * 0.085)

    elif name == "outliner_camera":
        # Camera silhouette + lens cone
        p.setPen(QPen(ac, 1.3))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 42))
        p.drawRoundedRect(QRectF(u * 0.14, u * 0.32, u * 0.48, u * 0.38), u * 0.06, u * 0.06)
        cone = QPainterPath()
        cone.moveTo(u * 0.62, u * 0.44)
        cone.lineTo(u * 0.86, u * 0.32)
        cone.lineTo(u * 0.86, u * 0.70)
        cone.lineTo(u * 0.62, u * 0.58)
        cone.closeSubpath()
        p.drawPath(cone)
        p.setPen(QPen(ac, 1.2))
        p.drawLine(QPointF(u * 0.24, u * 0.26), QPointF(u * 0.44, u * 0.26))

    elif name == "outliner_light":
        # Sun/light bulb rays
        p.setPen(QPen(ac, 1.3, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 60))
        p.drawEllipse(QPointF(u * 0.50, u * 0.50), u * 0.18, u * 0.18)
        for dx, dy in ((0, -1), (0, 1), (-1, 0), (1, 0), (0.7, 0.7), (-0.7, 0.7), (0.7, -0.7), (-0.7, -0.7)):
            p.drawLine(
                QPointF(u * (0.50 + dx * 0.27), u * (0.50 + dy * 0.27)),
                QPointF(u * (0.50 + dx * 0.39), u * (0.50 + dy * 0.39)),
            )

    elif name == "outliner_eye_on":
        eye = QPainterPath()
        eye.moveTo(u * 0.10, u * 0.50)
        eye.quadTo(u * 0.50, u * 0.16, u * 0.90, u * 0.50)
        eye.quadTo(u * 0.50, u * 0.84, u * 0.10, u * 0.50)
        p.setPen(QPen(ac, 1.3))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawPath(eye)
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(ac)
        p.drawEllipse(QPointF(u * 0.50, u * 0.50), u * 0.13, u * 0.13)

    elif name == "outliner_eye_off":
        dim = QColor(ac.red(), ac.green(), ac.blue(), 120)
        eye = QPainterPath()
        eye.moveTo(u * 0.14, u * 0.52)
        eye.quadTo(u * 0.50, u * 0.74, u * 0.86, u * 0.52)
        p.setPen(QPen(dim, 1.25, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawPath(eye)
        p.drawLine(QPointF(u * 0.20, u * 0.24), QPointF(u * 0.80, u * 0.78))

    elif name == "outliner_render_on":
        p.setPen(QPen(ac, 1.25))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 55))
        p.drawRoundedRect(QRectF(u * 0.14, u * 0.30, u * 0.72, u * 0.46), u * 0.08, u * 0.08)
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRect(QRectF(u * 0.34, u * 0.20, u * 0.32, u * 0.10))
        p.drawEllipse(QPointF(u * 0.50, u * 0.53), u * 0.14, u * 0.14)

    elif name == "outliner_render_off":
        dim = QColor(ac.red(), ac.green(), ac.blue(), 115)
        p.setPen(QPen(dim, 1.2))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRoundedRect(QRectF(u * 0.14, u * 0.30, u * 0.72, u * 0.46), u * 0.08, u * 0.08)
        p.drawEllipse(QPointF(u * 0.50, u * 0.53), u * 0.12, u * 0.12)
        p.drawLine(QPointF(u * 0.18, u * 0.24), QPointF(u * 0.82, u * 0.80))

    elif name == "outliner_check_on":
        p.setPen(QPen(ac, 1.3))
        p.setBrush(QColor(ac.red(), ac.green(), ac.blue(), 48))
        p.drawRoundedRect(QRectF(u * 0.18, u * 0.18, u * 0.64, u * 0.64), u * 0.10, u * 0.10)
        p.setPen(QPen(ac, 1.7, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        p.drawLine(QPointF(u * 0.32, u * 0.52), QPointF(u * 0.45, u * 0.66))
        p.drawLine(QPointF(u * 0.45, u * 0.66), QPointF(u * 0.70, u * 0.34))

    elif name == "outliner_check_off":
        dim = QColor(ac.red(), ac.green(), ac.blue(), 125)
        p.setPen(QPen(dim, 1.2))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRoundedRect(QRectF(u * 0.18, u * 0.18, u * 0.64, u * 0.64), u * 0.10, u * 0.10)

    elif name == "outliner_minus":
        p.setPen(QPen(ac, 1.8, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(u * 0.22, u * 0.50), QPointF(u * 0.78, u * 0.50))

    p.end()
    return pix


def get_icon(
    name: str,
    color: str = "#c8cfd9",
    accent: str = "#c8cfd9",
    size: int = 16,
    active_color: str | None = None,
) -> QIcon:
    """Generates a crisp grayscale 2x-DPI QIcon, optionally tinting gently when checked/active."""
    icon = QIcon()
    off_pix = _draw_icon_pixmap(name, color, accent, size)
    icon.addPixmap(off_pix, QIcon.Mode.Normal, QIcon.State.Off)
    if active_color is not None:
        on_pix = _draw_icon_pixmap(name, active_color, active_color, size)
        icon.addPixmap(on_pix, QIcon.Mode.Normal, QIcon.State.On)
        icon.addPixmap(on_pix, QIcon.Mode.Active, QIcon.State.On)
    return icon
