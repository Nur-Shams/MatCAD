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
        "accent": "#5ea8e6",
        "accent_dark": "#3b6d9c",
        "accent_light": "#7ec0f5",
        "selection": "#3b6d9c",
        "selection_light": "#5ea8e6",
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
    from .icons import ensure_chevron_assets

    p = UI_THEMES.get(theme_key, UI_THEMES["modo_charcoal"])
    chev_light, chev_bright = ensure_chevron_assets()
    chev_url = chev_light.as_posix()
    chev_hover_url = chev_bright.as_posix()
    chev_up_url = (chev_light.parent / "chevron_up_light.png").as_posix()
    chev_up_hover_url = (chev_light.parent / "chevron_up_bright.png").as_posix()
    return f"""
/* === Global Base: {p['label']} (Minimal DCC Sizing — Maximized Viewport) === */
QMainWindow, QDialog, QWidget {{
    background-color: {p['bg']};
    color: {p['text']};
    font-family: "Segoe UI", "Inter", "Noto Sans", sans-serif;
    font-size: 10px;
}}

/* === Unified Single-Row Frameless Top Bar (Menu + Centered Tabs + Window Controls) === */
QFrame#TopTitleMenuBar {{
    background-color: {p['bg_dark']};
    border-bottom: 1px solid {p['border_dark']};
    min-height: 25px;
    max-height: 25px;
}}
QFrame#TopTitleMenuBar QMenuBar {{
    background-color: transparent;
    color: {p['text']};
    border: none;
    padding: 0px;
    margin: 0px;
    min-height: 0px;
    max-height: 23px;
    font-size: 10.5px;
}}
QFrame#TopTitleMenuBar QMenuBar::item {{
    background: transparent;
    padding: 2px 5px;
    margin: 0px;
    border-radius: 2px;
}}
QFrame#TopTitleMenuBar QMenuBar::item:selected {{
    background-color: {p['btn_hover']};
    color: {p['text_bright']};
}}
QMenuBar {{
    background-color: {p['bg_dark']};
    color: {p['text']};
    border-bottom: 1px solid {p['border_dark']};
    padding: 0px 4px;
    min-height: 21px;
    font-size: 10.5px;
}}
QMenuBar::item {{
    background: transparent;
    padding: 2px 5px;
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
    font-size: 10.5px;
}}
QMenu::item {{
    padding: 3px 18px 3px 10px;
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

/* === Workspace Layout Tabs (Centered inside Top Menu Bar) === */
QFrame#ModoLayoutBar {{
    background-color: transparent;
    border: none;
    min-height: 23px;
    max-height: 24px;
}}
QToolButton#LayoutTabBtn {{
    background-color: transparent;
    color: {p['text_muted']};
    border: none;
    border-bottom: 2px solid transparent;
    border-radius: 0px;
    padding: 1px 6px;
    font-size: 10px;
    font-weight: 600;
    min-height: 21px;
    max-height: 23px;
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

/* === Modo Modes Toolbar (Exact Same Height as Top Menu Bar) === */
QToolBar#ModoModesBar {{
    background-color: {p['bg_alt']};
    border-bottom: 1px solid {p['border_dark']};
    spacing: 2px;
    padding: 0px 4px;
    min-height: 25px;
    max-height: 25px;
}}
QToolBar#ModoModesBar::separator {{
    width: 1px;
    background: {p['border_light']};
    margin: 4px 3px;
}}
QToolBar#ModoModesBar QLabel {{
    font-size: 10px;
    color: {p['text_muted']};
}}
QToolBar#ModoModesBar QComboBox {{
    min-height: 16px;
    max-height: 18px;
    font-size: 10px;
    padding: 0px 16px 0px 5px;
}}
QToolBar#ModoModesBar QComboBox::drop-down {{
    width: 15px;
}}
QToolBar#ModoModesBar QToolButton {{
    min-height: 16px;
    max-height: 19px;
    font-size: 10px;
    padding: 0px 5px;
}}

/* === Minimal Compact Buttons === */
QToolButton, QPushButton {{
    background-color: {p['btn_bg']};
    color: {p['text']};
    border: 1px solid {p['border_light']};
    border-bottom-color: {p['border_dark']};
    border-radius: 2px;
    padding: 1px 5px;
    min-height: 17px;
    font-size: 10px;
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

/* Mode & Gizmo Icon buttons (Vert / Edge / Poly / Item, Q / W / E / R / Y / T) */
QToolButton#ModeBtn, QToolButton#IconModeBtn, QToolButton#IconGizmoBtn {{
    padding: 0px;
    min-width: 21px;
    max-width: 23px;
    min-height: 18px;
    max-height: 19px;
    border-radius: 2px;
}}
QToolButton#IconModeBtn:checked {{
    background-color: {p['accent_dark']};
    border: 1px solid {p['accent_light']};
}}
QToolButton#IconGizmoBtn:checked {{
    background-color: {p['selection']};
    border: 1px solid {p['selection_light']};
}}

/* Frameless Window Chrome Controls (Top-Right MenuBar Corner) */
QToolButton#WinCtrlBtn, QToolButton#WinCloseBtn {{
    background-color: transparent;
    border: none;
    border-radius: 0px;
    min-width: 28px;
    max-width: 28px;
    min-height: 22px;
    max-height: 24px;
    padding: 0px;
}}
QToolButton#WinCtrlBtn:hover {{
    background-color: {p['btn_hover']};
}}
QToolButton#WinCloseBtn:hover {{
    background-color: #c42b1c;
}}

/* Viewport Icon Buttons (Grid / Fit / Split Switcher / Per-Viewport Settings Gear) */
QToolButton#VpIconBtn, QToolButton#VpSplitIconBtn, QToolButton#VpSettingsBtn {{
    background-color: {p['btn_bg']};
    border: 1px solid {p['border']};
    border-radius: 2px;
    min-width: 19px;
    max-width: 21px;
    min-height: 15px;
    max-height: 16px;
    padding: 0px;
}}
QToolButton#VpIconBtn:hover, QToolButton#VpSplitIconBtn:hover, QToolButton#VpSettingsBtn:hover {{
    background-color: {p['btn_hover']};
    border-color: {p['selection_light']};
}}
QToolButton#VpIconBtn:checked, QToolButton#VpSplitIconBtn:checked {{
    background-color: {p['selection']};
    border-color: {p['selection_light']};
}}

/* Active vs Planned Tool Palette Buttons */
QPushButton#ToolBtn {{
    text-align: left;
    padding: 1px 3px;
    min-height: 16px;
    max-height: 18px;
    font-size: 9.5px;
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
    padding: 1px 6px;
    min-height: 16px;
    font-size: 9.5px;
}}
QPushButton#DropToolBtn:hover {{
    background-color: {p['selection_light']};
}}
QPushButton#ToolOkBtn {{
    background-color: {p['accent_dark']};
    border: 1px solid {p['accent_light']};
    color: {p['text_bright']};
    font-weight: 700;
    padding: 1px 6px;
    min-height: 19px;
    font-size: 9.5px;
}}
QPushButton#ToolOkBtn:hover {{
    background-color: {p['accent']};
}}
QPushButton#ToolCancelBtn {{
    background-color: {p['btn_bg']};
    border: 1px solid {p['border_light']};
    color: {p['text']};
    font-weight: 600;
    padding: 1px 6px;
    min-height: 19px;
    font-size: 9.5px;
}}
QPushButton#ToolCancelBtn:hover {{
    background-color: #7a2e2e;
    border-color: #c95c5c;
    color: #ffffff;
}}

/* === Far-Left Blender-Style Vertical Tool Icon Strip (36px) === */
QFrame#ModoToolRail {{
    background-color: {p['rail_bg']};
    border-right: 1px solid {p['border_dark']};
    min-width: 36px;
    max-width: 36px;
}}
QToolButton#ModoRailTab {{
    background-color: transparent;
    color: {p['text_muted']};
    border: none;
    border-left: 2px solid transparent;
    border-radius: 3px;
    padding: 0px;
    min-width: 30px;
    max-width: 32px;
    min-height: 28px;
    max-height: 30px;
}}
QToolButton#ModoRailTab:hover {{
    background-color: {p['rail_hover']};
    color: {p['text_bright']};
}}
QToolButton#ModoRailTab:checked {{
    background-color: {p['rail_checked']};
    color: {p['text_bright']};
    border-left: 2px solid {p['accent']};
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
    font-size: 9.5px;
    font-weight: 700;
    letter-spacing: 0.5px;
    text-transform: uppercase;
    padding: 2px 5px;
}}
QLabel#SubHeader {{
    color: {p['text_muted']};
    font-size: 9.5px;
    font-weight: 700;
    text-transform: uppercase;
    letter-spacing: 0.4px;
    padding: 1px 2px;
}}
QLabel#HintLabel {{
    color: {p['text_muted']};
    font-size: 9.5px;
}}

/* === Standard GroupBox & Toolset Group Boundary Box === */
QGroupBox {{
    border: 1px solid {p['border']};
    border-radius: 3px;
    margin-top: 7px;
    padding: 5px 4px 4px 4px;
    background-color: {p['toolset_bg']};
    font-size: 9.5px;
    font-weight: 700;
    color: {p['text']};
}}
QGroupBox::title {{
    subcontrol-origin: margin;
    left: 6px;
    padding: 0 3px;
}}
QGroupBox#ToolsetBox {{
    border: 1px solid {p['toolset_border']};
    border-radius: 3px;
    margin-top: 7px;
    padding: 5px 3px 3px 3px;
    background-color: {p['toolset_bg']};
    font-size: 9.5px;
    font-weight: 700;
    color: {p['text']};
}}
QGroupBox#ToolsetBox::title {{
    subcontrol-origin: margin;
    left: 6px;
    padding: 0 3px;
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
    min-height: 20px;
    max-height: 20px;
}}
QFrame#ViewportBar QComboBox {{
    min-height: 15px;
    max-height: 16px;
    font-size: 9.5px;
    padding: 0px 16px 0px 4px;
}}
QFrame#ViewportBar QComboBox::drop-down {{
    width: 14px;
    border-left: 1px solid {p['border_light']};
    background-color: {p['btn_bg']};
}}
QFrame#ViewportBar QToolButton {{
    min-height: 15px;
    max-height: 16px;
    font-size: 9.5px;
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
    padding: 2px 6px;
    border: 1px solid {p['border_dark']};
    border-bottom: none;
    margin-right: 1px;
    font-size: 10px;
    font-weight: 600;
    min-height: 15px;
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
    font-size: 10px;
    outline: 0;
    gridline-color: {p['bg_alt']};
}}
QTreeWidget::item, QListWidget::item {{
    padding: 1px 3px;
    min-height: 15px;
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
    padding: 1px 4px;
    border: none;
    border-right: 1px solid {p['border']};
    border-bottom: 1px solid {p['border']};
    font-size: 9.5px;
    font-weight: 600;
}}

/* === Compact Inputs, SpinBoxes & Unmistakable Combos with Crisp Chevron Arrow === */
QLineEdit, QDoubleSpinBox, QSpinBox {{
    background-color: {p['input_bg']};
    color: {p['text_bright']};
    border: 1px solid {p['border']};
    border-radius: 2px;
    padding: 0px 3px;
    min-height: 16px;
    max-height: 18px;
    font-size: 10px;
}}
QSpinBox::up-button, QDoubleSpinBox::up-button {{
    subcontrol-origin: border;
    subcontrol-position: top right;
    width: 13px;
    background-color: {p['btn_bg']};
    border-left: 1px solid {p['border_light']};
    border-bottom: 1px solid {p['border_dark']};
    border-top-right-radius: 1px;
}}
QSpinBox::down-button, QDoubleSpinBox::down-button {{
    subcontrol-origin: border;
    subcontrol-position: bottom right;
    width: 13px;
    background-color: {p['btn_bg']};
    border-left: 1px solid {p['border_light']};
    border-bottom-right-radius: 1px;
}}
QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover {{
    background-color: {p['btn_hover']};
}}
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {{
    image: url("{chev_up_url}");
    width: 7px;
    height: 7px;
}}
QSpinBox::up-arrow:hover, QDoubleSpinBox::up-arrow:hover {{
    image: url("{chev_up_hover_url}");
}}
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow {{
    image: url("{chev_url}");
    width: 7px;
    height: 7px;
}}
QSpinBox::down-arrow:hover, QDoubleSpinBox::down-arrow:hover {{
    image: url("{chev_hover_url}");
}}
QComboBox {{
    background-color: {p['input_bg']};
    color: {p['text_bright']};
    border: 1px solid {p['border_light']};
    border-radius: 2px;
    padding: 0px 18px 0px 5px;
    min-height: 16px;
    max-height: 19px;
    font-size: 10px;
}}
QComboBox:hover {{
    border-color: {p['selection_light']};
}}
QLineEdit:focus, QDoubleSpinBox:focus, QSpinBox:focus, QComboBox:focus {{
    border-color: {p['accent']};
}}
QComboBox::drop-down {{
    subcontrol-origin: padding;
    subcontrol-position: top right;
    width: 16px;
    background-color: {p['btn_bg']};
    border-left: 1px solid {p['border_light']};
    border-top-right-radius: 1px;
    border-bottom-right-radius: 1px;
}}
QComboBox::drop-down:hover {{
    background-color: {p['btn_hover']};
}}
QComboBox::down-arrow {{
    image: url("{chev_url}");
    width: 8px;
    height: 8px;
}}
QComboBox::down-arrow:hover, QComboBox::down-arrow:on {{
    image: url("{chev_hover_url}");
}}
QComboBox QAbstractItemView {{
    background-color: {p['bg']};
    color: {p['text']};
    selection-background-color: {p['selection']};
    border: 1px solid {p['border_light']};
    font-size: 10px;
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
    width: 8px;
    height: 10px;
    margin: -4px 0;
    border-radius: 2px;
}}
QSlider::handle:horizontal:hover {{
    background: {p['accent']};
}}

/* === Checkboxes & Radios === */
QCheckBox, QRadioButton {{
    spacing: 4px;
    font-size: 10px;
}}

/* === Command History & Python Console === */
QPlainTextEdit {{
    background-color: {p['bg_darker']};
    color: {p['text']};
    border: none;
    font-family: "JetBrains Mono", "Cascadia Code", "Consolas", monospace;
    font-size: 10px;
}}

/* === Minimal Bottom Status Bar (19px) === */
QStatusBar {{
    background-color: {p['bg_dark']};
    color: {p['text_muted']};
    border-top: 1px solid {p['border_dark']};
    font-size: 9.5px;
    min-height: 19px;
    max-height: 19px;
}}
QStatusBar::item {{
    border: none;
}}
QStatusBar QLabel {{
    background: transparent;
    color: {p['text_muted']};
    padding: 0 4px;
    font-size: 9.5px;
}}
QPushButton#BackendBadge {{
    background-color: {p['accent_dark']};
    color: {p['text_bright']};
    border: none;
    border-radius: 0px;
    padding: 0px 7px;
    min-height: 16px;
    max-height: 18px;
    font-size: 9.5px;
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
    padding: 0px 5px;
    min-height: 14px;
    max-height: 15px;
    font-size: 9.5px;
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
