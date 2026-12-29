"""Multi-theme QSS engine (Modo Charcoal, Autodesk Maya Dark, Modo Classic Blue) + Viewport BG themes."""

from __future__ import annotations

# ---------------------------------------------------------------------------
# Viewport Background Themes: key -> (Display Label, (R, G, B) linear HDR)
# ---------------------------------------------------------------------------
VIEWPORT_BG_THEMES: dict[str, tuple[str, tuple[float, float, float]]] = {
    "modo_slate": ("Modo Studio Slate", (0.032, 0.036, 0.044)),
    "maya_vp2": ("Maya Viewport 2.0", (0.048, 0.056, 0.068)),
    "modo_blue": ("Modo Classic Blue", (0.028, 0.048, 0.078)),
    "dark_obsidian": ("Dark Obsidian", (0.012, 0.014, 0.018)),
    "light_clay": ("Light Clay Studio", (0.145, 0.155, 0.168)),
}

# ---------------------------------------------------------------------------
# UI Themes: key -> palette tokens
# ---------------------------------------------------------------------------
UI_THEMES: dict[str, dict[str, str]] = {
    "modo_charcoal": {
        "label": "Modo Charcoal (Default)",
        "bg": "#2b2b2e",
        "bg_alt": "#313136",
        "bg_dark": "#242427",
        "bg_darker": "#1f1f23",
        "bg_strip": "#222225",
        "panel_hdr": "#27272b",
        "border": "#414149",
        "border_dark": "#19191c",
        "border_light": "#4f4f58",
        "toolset_bg": "#29292e",
        "toolset_border": "#4a4a55",
        "text": "#d0d0d4",
        "text_muted": "#9c9ca4",
        "text_bright": "#ffffff",
        "btn_bg": "#3f3f46",
        "btn_hover": "#4b4b54",
        "btn_pressed": "#2c2c31",
        "btn_live_bg": "#43434b",
        "btn_planned_bg": "#35353b",
        "accent": "#f0821e",
        "accent_dark": "#d97218",
        "accent_light": "#f59438",
        "selection": "#3b6ea5",
        "selection_light": "#5285a6",
        "input_bg": "#232327",
        "rail_bg": "#242428",
        "rail_btn": "#2a2a2f",
        "rail_hover": "#35353c",
        "rail_checked": "#38383f",
    },
    "maya_dark": {
        "label": "Autodesk Maya Dark",
        "bg": "#373737",
        "bg_alt": "#404040",
        "bg_dark": "#2d2d2d",
        "bg_darker": "#242424",
        "bg_strip": "#2b2b2b",
        "panel_hdr": "#323232",
        "border": "#505050",
        "border_dark": "#202020",
        "border_light": "#5e5e5e",
        "toolset_bg": "#333333",
        "toolset_border": "#565656",
        "text": "#d8d8d8",
        "text_muted": "#a8a8a8",
        "text_bright": "#ffffff",
        "btn_bg": "#4c4c4c",
        "btn_hover": "#5a5a5a",
        "btn_pressed": "#343434",
        "btn_live_bg": "#515151",
        "btn_planned_bg": "#414141",
        "accent": "#5285a6",
        "accent_dark": "#427190",
        "accent_light": "#6ca2c4",
        "selection": "#5285a6",
        "selection_light": "#6ca2c4",
        "input_bg": "#2a2a2a",
        "rail_bg": "#2e2e2e",
        "rail_btn": "#363636",
        "rail_hover": "#444444",
        "rail_checked": "#4b4b4b",
    },
    "modo_blue": {
        "label": "Modo Classic Blue",
        "bg": "#242d38",
        "bg_alt": "#2b3644",
        "bg_dark": "#1d252f",
        "bg_darker": "#182029",
        "bg_strip": "#1a222c",
        "panel_hdr": "#202a36",
        "border": "#3c4b5e",
        "border_dark": "#141a22",
        "border_light": "#4c5f76",
        "toolset_bg": "#212a35",
        "toolset_border": "#465970",
        "text": "#d4dfec",
        "text_muted": "#93a5bb",
        "text_bright": "#ffffff",
        "btn_bg": "#344354",
        "btn_hover": "#405368",
        "btn_pressed": "#232e3b",
        "btn_live_bg": "#38495c",
        "btn_planned_bg": "#2b3746",
        "accent": "#4d94d4",
        "accent_dark": "#397bb8",
        "accent_light": "#6eb0eb",
        "selection": "#3c7ab4",
        "selection_light": "#5b9ad4",
        "input_bg": "#1b232d",
        "rail_bg": "#1c242e",
        "rail_btn": "#232d3a",
        "rail_hover": "#2e3c4d",
        "rail_checked": "#344559",
    },
}


def get_ui_stylesheet(theme_key: str = "modo_charcoal") -> str:
    """Generates a complete minimal-sizing DCC stylesheet for the chosen UI theme."""
    p = UI_THEMES.get(theme_key, UI_THEMES["modo_charcoal"])
    return f"""
/* === Global Base: {p['label']} (Minimal DCC Sizing) === */
QMainWindow, QDialog, QWidget {{
    background-color: {p['bg']};
    color: {p['text']};
    font-family: "Segoe UI", "Inter", "Noto Sans", sans-serif;
    font-size: 11px;
}}

/* === Top Menu Bar (Compact 21px) === */
QMenuBar {{
    background-color: {p['bg_dark']};
    color: {p['text']};
    border-bottom: 1px solid {p['border_dark']};
    padding: 0px 4px;
    min-height: 21px;
    font-size: 11px;
}}
QMenuBar::item {{
    background: transparent;
    padding: 2px 7px;
    border-radius: 2px;
}}
QMenuBar::item:selected {{
    background-color: {p['btn_hover']};
    color: {p['text_bright']};
}}
QMenu {{
    background-color: {p['bg']};
    color: {p['text']};
    border: 1px solid {p['border_light']};
    padding: 3px 0px;
    font-size: 11px;
}}
QMenu::item {{
    padding: 3px 20px 3px 12px;
}}
QMenu::item:selected {{
    background-color: {p['selection']};
    color: {p['text_bright']};
}}
QMenu::separator {{
    height: 1px;
    background: {p['border']};
    margin: 3px 6px;
}}

/* === Modo Top Layout Switcher Strip (21px) === */
QFrame#ModoLayoutBar {{
    background-color: {p['bg_strip']};
    border-bottom: 1px solid {p['border_dark']};
    min-height: 21px;
    max-height: 21px;
}}
QToolButton#LayoutTabBtn {{
    background-color: transparent;
    color: {p['text_muted']};
    border: none;
    border-bottom: 2px solid transparent;
    border-radius: 0px;
    padding: 2px 9px;
    font-size: 10.5px;
    font-weight: 600;
    min-height: 18px;
}}
QToolButton#LayoutTabBtn:hover {{
    color: {p['text_bright']};
    background-color: {p['bg_alt']};
}}
QToolButton#LayoutTabBtn:checked {{
    color: {p['text_bright']};
    background-color: {p['bg_alt']};
    border-bottom: 2px solid {p['accent']};
}}

/* === Modo Modes Toolbar === */
QToolBar#ModoModesBar {{
    background-color: {p['bg_alt']};
    border-bottom: 1px solid {p['border_dark']};
    spacing: 2px;
    padding: 2px 5px;
    min-height: 25px;
}}
QToolBar#ModoModesBar::separator {{
    width: 1px;
    background: {p['border_light']};
    margin: 3px 4px;
}}

/* === Minimal Compact Buttons === */
QToolButton, QPushButton {{
    background-color: {p['btn_bg']};
    color: {p['text']};
    border: 1px solid {p['border_light']};
    border-bottom-color: {p['border_dark']};
    border-radius: 2px;
    padding: 1px 6px;
    min-height: 18px;
    font-size: 10.5px;
}}
QToolButton:hover, QPushButton:hover {{
    background-color: {p['btn_hover']};
    border-color: {p['selection_light']};
    color: {p['text_bright']};
}}
QToolButton:pressed, QPushButton:pressed {{
    background-color: {p['btn_pressed']};
}}
QToolButton:checked, QPushButton:checked {{
    background-color: {p['accent_dark']};
    border: 1px solid {p['accent_light']};
    color: {p['text_bright']};
    font-weight: 600;
}}

/* Mode buttons (Vert / Edge / Poly / Item) */
QToolButton#ModeBtn {{
    padding: 1px 8px;
    min-height: 19px;
    font-weight: 600;
}}
QToolButton#ModeBtn:checked {{
    background-color: {p['accent_dark']};
    border-color: {p['accent_light']};
    color: {p['text_bright']};
}}

/* Viewport Layout Switcher Buttons (Single / Dual / Quad) */
QToolButton#VpLayoutBtn {{
    padding: 1px 7px;
    min-height: 18px;
    font-size: 10px;
    font-weight: 600;
}}
QToolButton#VpLayoutBtn:checked {{
    background-color: {p['selection']};
    border-color: {p['selection_light']};
    color: {p['text_bright']};
}}

/* Active vs Planned Tool Palette Buttons */
QPushButton#ToolBtn {{
    text-align: left;
    padding: 2px 6px;
    min-height: 19px;
    max-height: 21px;
    font-size: 10.5px;
}}
QPushButton#ToolBtn[live="true"] {{
    background-color: {p['btn_live_bg']};
    color: {p['text_bright']};
    border-left: 2px solid {p['selection_light']};
}}
QPushButton#ToolBtn[live="true"]:hover {{
    background-color: {p['btn_hover']};
    border-left: 2px solid {p['accent']};
}}
QPushButton#ToolBtn[planned="true"] {{
    background-color: {p['btn_planned_bg']};
    color: {p['text_muted']};
    border-color: {p['border']};
}}
QPushButton#ToolBtn[planned="true"]:hover {{
    background-color: {p['btn_bg']};
    color: {p['text_bright']};
    border-color: {p['border_light']};
}}
QPushButton#ToolBtn:checked {{
    background-color: {p['accent_dark']};
    border-color: {p['accent_light']};
    border-left: 2px solid {p['text_bright']};
    color: {p['text_bright']};
    font-weight: 600;
}}

QPushButton#DropToolBtn {{
    background-color: {p['selection']};
    border-color: {p['selection_light']};
    color: {p['text_bright']};
    font-weight: 600;
    padding: 1px 7px;
}}
QPushButton#DropToolBtn:hover {{
    background-color: {p['selection_light']};
}}

/* === Far-Left Modo Vertical Tool Tab Rail (Equal-width 82px Edge-to-Edge) === */
QFrame#ModoToolRail {{
    background-color: {p['rail_bg']};
    border-right: 1px solid {p['border_dark']};
    min-width: 82px;
    max-width: 82px;
}}
QToolButton#ModoRailTab {{
    background-color: {p['rail_btn']};
    color: {p['text_muted']};
    border: none;
    border-bottom: 1px solid {p['border_dark']};
    border-left: 3px solid transparent;
    border-radius: 0px;
    padding: 4px 5px;
    text-align: left;
    font-size: 10.5px;
    font-weight: 600;
    min-height: 21px;
    max-height: 23px;
}}
QToolButton#ModoRailTab:hover {{
    background-color: {p['rail_hover']};
    color: {p['text_bright']};
}}
QToolButton#ModoRailTab:checked {{
    background-color: {p['rail_checked']};
    color: {p['text_bright']};
    border-left: 3px solid {p['accent']};
}}

/* === Docked Panels & Section Headers === */
QFrame#PanelSurface {{
    background-color: {p['bg_alt']};
    border: 1px solid {p['border_dark']};
}}
QFrame#PanelHeaderBar {{
    background-color: {p['panel_hdr']};
    border-top: 1px solid {p['border_dark']};
    border-bottom: 1px solid {p['border_dark']};
}}
QLabel#PanelHeader {{
    background-color: {p['panel_hdr']};
    color: {p['text']};
    border-bottom: 1px solid {p['border_dark']};
    font-size: 10px;
    font-weight: 700;
    letter-spacing: 0.6px;
    text-transform: uppercase;
    padding: 3px 6px;
}}
QLabel#SubHeader {{
    color: {p['text_muted']};
    font-size: 10px;
    font-weight: 700;
    text-transform: uppercase;
    letter-spacing: 0.5px;
    padding: 2px 2px 1px 2px;
}}
QLabel#HintLabel {{
    color: {p['text_muted']};
    font-size: 10px;
}}

/* === Standard GroupBox & Toolset Group Boundary Box === */
QGroupBox {{
    border: 1px solid {p['border']};
    border-radius: 3px;
    margin-top: 8px;
    padding: 6px 5px 5px 5px;
    background-color: {p['toolset_bg']};
    font-size: 10px;
    font-weight: 700;
    color: {p['text']};
}}
QGroupBox::title {{
    subcontrol-origin: margin;
    left: 6px;
    padding: 0 4px;
}}
QGroupBox#ToolsetBox {{
    border: 1px solid {p['toolset_border']};
    border-radius: 3px;
    margin-top: 9px;
    padding: 7px 4px 5px 4px;
    background-color: {p['toolset_bg']};
    font-size: 10px;
    font-weight: 700;
    color: {p['text']};
}}
QGroupBox#ToolsetBox::title {{
    subcontrol-origin: margin;
    left: 7px;
    padding: 0 4px;
    background-color: {p['bg_alt']};
}}

/* === Multi-Viewport Pane Frame & Per-Pane Modo Header Bar === */
QFrame#ViewportPane {{
    border: 1px solid {p['border_dark']};
    background-color: {p['bg_darker']};
}}
QFrame#ViewportPane[active="true"] {{
    border: 1px solid {p['accent']};
}}
QFrame#ViewportBar {{
    background-color: {p['panel_hdr']};
    border-bottom: 1px solid {p['border_dark']};
    min-height: 21px;
    max-height: 21px;
}}
QFrame#ViewportBar QComboBox, QFrame#ViewportBar QToolButton {{
    min-height: 16px;
    max-height: 17px;
    font-size: 10px;
    padding: 0px 4px;
}}

/* === Compact Tabs === */
QTabWidget::pane {{
    border: 1px solid {p['border_dark']};
    border-top: none;
    background-color: {p['bg']};
}}
QTabBar::tab {{
    background-color: {p['bg_dark']};
    color: {p['text_muted']};
    padding: 3px 8px;
    border: 1px solid {p['border_dark']};
    border-bottom: none;
    margin-right: 1px;
    font-size: 10.5px;
    font-weight: 600;
    min-height: 17px;
}}
QTabBar::tab:hover {{
    background-color: {p['bg_alt']};
    color: {p['text_bright']};
}}
QTabBar::tab:selected {{
    background-color: {p['bg_alt']};
    color: {p['text_bright']};
    border-top: 2px solid {p['accent']};
}}

/* === Trees, Lists, Tables === */
QTreeWidget, QListWidget, QTableWidget {{
    background-color: {p['bg_dark']};
    alternate-background-color: {p['toolset_bg']};
    border: 1px solid {p['border']};
    color: {p['text']};
    font-size: 10.5px;
    outline: 0;
    gridline-color: {p['bg_alt']};
}}
QTreeWidget::item, QListWidget::item {{
    padding: 2px 3px;
    min-height: 17px;
}}
QTreeWidget::item:hover, QListWidget::item:hover {{
    background-color: {p['btn_bg']};
}}
QTreeWidget::item:selected, QListWidget::item:selected, QTableWidget::item:selected {{
    background-color: {p['selection']};
    color: {p['text_bright']};
}}
QHeaderView::section {{
    background-color: {p['panel_hdr']};
    color: {p['text_muted']};
    padding: 2px 5px;
    border: none;
    border-right: 1px solid {p['border']};
    border-bottom: 1px solid {p['border']};
    font-size: 10px;
    font-weight: 600;
}}

/* === Compact Inputs, SpinBoxes & Combos === */
QLineEdit, QDoubleSpinBox, QSpinBox, QComboBox {{
    background-color: {p['input_bg']};
    color: {p['text_bright']};
    border: 1px solid {p['border']};
    border-radius: 2px;
    padding: 1px 4px;
    min-height: 18px;
    max-height: 20px;
    font-size: 10.5px;
}}
QLineEdit:focus, QDoubleSpinBox:focus, QSpinBox:focus, QComboBox:focus {{
    border-color: {p['accent']};
}}
QComboBox::drop-down {{
    width: 14px;
    border-left: 1px solid {p['border']};
}}
QComboBox QAbstractItemView {{
    background-color: {p['bg']};
    color: {p['text']};
    selection-background-color: {p['selection']};
    border: 1px solid {p['border_light']};
    font-size: 10.5px;
}}

/* === Compact Sliders === */
QSlider::groove:horizontal {{
    height: 3px;
    background: {p['bg_darker']};
    border: 1px solid {p['border']};
    border-radius: 1px;
}}
QSlider::sub-page:horizontal {{
    background: {p['selection_light']};
    border-radius: 1px;
}}
QSlider::handle:horizontal {{
    background: {p['text']};
    border: 1px solid {p['border_dark']};
    width: 9px;
    height: 11px;
    margin: -5px 0;
    border-radius: 2px;
}}
QSlider::handle:horizontal:hover {{
    background: {p['accent']};
}}

/* === Checkboxes & Radios === */
QCheckBox, QRadioButton {{
    spacing: 5px;
    font-size: 10.5px;
}}

/* === Command History & Python Console === */
QPlainTextEdit {{
    background-color: {p['bg_darker']};
    color: {p['text']};
    border: none;
    font-family: "JetBrains Mono", "Cascadia Code", "Consolas", monospace;
    font-size: 10.5px;
}}

/* === Minimal Bottom Status Bar (21px) === */
QStatusBar {{
    background-color: {p['bg_dark']};
    color: {p['text_muted']};
    border-top: 1px solid {p['border_dark']};
    font-size: 10.5px;
    min-height: 21px;
    max-height: 21px;
}}
QStatusBar::item {{
    border: none;
}}
QStatusBar QLabel {{
    background: transparent;
    color: {p['text_muted']};
    padding: 0 5px;
    font-size: 10.5px;
}}
QPushButton#BackendBadge {{
    background-color: {p['accent_dark']};
    color: {p['text_bright']};
    border: none;
    border-radius: 0px;
    padding: 1px 8px;
    min-height: 18px;
    max-height: 20px;
    font-size: 10px;
    font-weight: 700;
}}
QPushButton#BackendBadge:hover {{
    background-color: {p['accent']};
}}
QToolButton#StatusToggleBtn {{
    background-color: {p['bg_alt']};
    color: {p['text_muted']};
    border: 1px solid {p['border']};
    border-radius: 2px;
    padding: 0px 6px;
    min-height: 16px;
    max-height: 17px;
    font-size: 10px;
    font-weight: 600;
}}
QToolButton#StatusToggleBtn:checked {{
    background-color: {p['selection']};
    border-color: {p['selection_light']};
    color: {p['text_bright']};
}}

/* === Preferences Dialog Banner === */
QLabel#PrefsBanner {{
    background-color: {p['panel_hdr']};
    color: {p['text_bright']};
    border-bottom: 1px solid {p['border']};
    padding: 6px 10px;
    font-size: 12px;
    font-weight: 700;
}}

/* === Crisp Splitters & Slim Scrollbars === */
QSplitter::handle {{
    background-color: {p['border_dark']};
}}
QSplitter::handle:horizontal {{
    width: 2px;
}}
QSplitter::handle:vertical {{
    height: 2px;
}}
QScrollBar:vertical {{
    background: {p['bg_dark']};
    width: 8px;
}}
QScrollBar::handle:vertical {{
    background: {p['border_light']};
    min-height: 20px;
    border-radius: 3px;
}}
QScrollBar::handle:vertical:hover {{
    background: {p['selection_light']};
}}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {{
    height: 0px;
}}
"""


MODO_MAYA_QSS = get_ui_stylesheet("modo_charcoal")
MAYA_VSCODE_QSS = MODO_MAYA_QSS
