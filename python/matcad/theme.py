"""Foundry Modo + Autodesk Maya hybrid dark charcoal/slate theme with minimal DCC sizing."""

MODO_MAYA_QSS = """
/* === Global Base: Modo Neutral Charcoal + Maya Dark Slate (Minimal Sizing) === */
QMainWindow, QDialog, QWidget {
    background-color: #2b2b2e;
    color: #d0d0d4;
    font-family: "Segoe UI", "Inter", "Noto Sans", sans-serif;
    font-size: 11px;
}

/* === Top Menu Bar (Compact 22px) === */
QMenuBar {
    background-color: #242427;
    color: #c8c8cc;
    border-bottom: 1px solid #18181a;
    padding: 0px 4px;
    min-height: 21px;
    font-size: 11px;
}
QMenuBar::item {
    background: transparent;
    padding: 2px 7px;
    border-radius: 2px;
}
QMenuBar::item:selected {
    background-color: #3d3d43;
    color: #ffffff;
}
QMenu {
    background-color: #2a2a2e;
    color: #d4d4d8;
    border: 1px solid #47474e;
    padding: 3px 0px;
    font-size: 11px;
}
QMenu::item {
    padding: 3px 20px 3px 12px;
}
QMenu::item:selected {
    background-color: #3b6ea5;
    color: #ffffff;
}
QMenu::separator {
    height: 1px;
    background: #3e3e44;
    margin: 3px 6px;
}

/* === Modo Top Layout Switcher Strip (21px) === */
QFrame#ModoLayoutBar {
    background-color: #222225;
    border-bottom: 1px solid #161618;
    min-height: 21px;
    max-height: 21px;
}
QToolButton#LayoutTabBtn {
    background-color: transparent;
    color: #9c9ca4;
    border: none;
    border-bottom: 2px solid transparent;
    border-radius: 0px;
    padding: 2px 9px;
    font-size: 10.5px;
    font-weight: 600;
    min-height: 18px;
}
QToolButton#LayoutTabBtn:hover {
    color: #e4e4e8;
    background-color: #2f2f34;
}
QToolButton#LayoutTabBtn:checked {
    color: #ffffff;
    background-color: #323237;
    border-bottom: 2px solid #f0821e;
}

/* === Modo Modes Toolbar (Vertices/Edges/Polygons/Items + Action Center + Falloff) === */
QToolBar#ModoModesBar {
    background-color: #313136;
    border-bottom: 1px solid #1a1a1d;
    spacing: 2px;
    padding: 2px 5px;
    min-height: 25px;
}
QToolBar#ModoModesBar::separator {
    width: 1px;
    background: #48484f;
    margin: 3px 4px;
}

/* === Minimal Compact Buttons (Modo Flat Bevel + Maya Slate) === */
QToolButton, QPushButton {
    background-color: #3f3f46;
    color: #d4d4d8;
    border: 1px solid #4f4f58;
    border-top-color: #585862;
    border-bottom-color: #26262a;
    border-radius: 2px;
    padding: 1px 6px;
    min-height: 18px;
    font-size: 10.5px;
}
QToolButton:hover, QPushButton:hover {
    background-color: #4b4b54;
    border-color: #666672;
    color: #ffffff;
}
QToolButton:pressed, QPushButton:pressed {
    background-color: #2c2c31;
}
QToolButton:checked, QPushButton:checked {
    background-color: #d97218;
    border: 1px solid #f59438;
    color: #ffffff;
    font-weight: 600;
}

/* Mode buttons (Vert / Edge / Poly / Mat / Item) */
QToolButton#ModeBtn {
    padding: 1px 8px;
    min-height: 19px;
    font-weight: 600;
}
QToolButton#ModeBtn:checked {
    background-color: #e07a1a;
    border-color: #ff9d42;
    color: #ffffff;
}

/* Active vs Planned Tool Palette Buttons */
QPushButton#ToolBtn {
    text-align: left;
    padding: 2px 6px;
    min-height: 19px;
    max-height: 21px;
    font-size: 10.5px;
}
QPushButton#ToolBtn[live="true"] {
    background-color: #43434b;
    color: #ededf0;
    border-left: 2px solid #5285a6;
}
QPushButton#ToolBtn[live="true"]:hover {
    background-color: #4f4f59;
    border-left: 2px solid #f0821e;
}
QPushButton#ToolBtn[planned="true"] {
    background-color: #35353b;
    color: #9e9ea8;
    border-color: #414149;
}
QPushButton#ToolBtn[planned="true"]:hover {
    background-color: #3f3f47;
    color: #d4d4dc;
    border-color: #5a5a66;
}
QPushButton#ToolBtn:checked {
    background-color: #d97218;
    border-color: #f59438;
    border-left: 2px solid #ffd099;
    color: #ffffff;
    font-weight: 600;
}

QPushButton#DropToolBtn {
    background-color: #3a5d7c;
    border-color: #5285a6;
    color: #ffffff;
    font-weight: 600;
    padding: 1px 7px;
}
QPushButton#DropToolBtn:hover {
    background-color: #4a7398;
}

/* === Far-Left Modo Vertical Tool Tab Rail (Compact 64px) === */
QFrame#ModoToolRail {
    background-color: #242428;
    border-right: 1px solid #19191c;
    min-width: 66px;
    max-width: 66px;
}
QToolButton#ModoRailTab {
    background-color: #2a2a2f;
    color: #a6a6b0;
    border: none;
    border-bottom: 1px solid #1d1d21;
    border-left: 2px solid transparent;
    border-radius: 0px;
    padding: 4px 5px;
    text-align: left;
    font-size: 10px;
    font-weight: 600;
    min-height: 20px;
    max-height: 22px;
}
QToolButton#ModoRailTab:hover {
    background-color: #35353c;
    color: #ececf0;
}
QToolButton#ModoRailTab:checked {
    background-color: #38383f;
    color: #ffffff;
    border-left: 2px solid #f0821e;
}

/* === Docked Panels & Section Headers === */
QFrame#PanelSurface {
    background-color: #313136;
    border: 1px solid #1e1e22;
}
QLabel#PanelHeader {
    background-color: #27272b;
    color: #b4b4be;
    border-bottom: 1px solid #1b1b1e;
    font-size: 10px;
    font-weight: 700;
    letter-spacing: 0.6px;
    text-transform: uppercase;
    padding: 3px 6px;
}
QLabel#SubHeader {
    color: #9e9ea8;
    font-size: 10px;
    font-weight: 700;
    text-transform: uppercase;
    letter-spacing: 0.5px;
    padding: 3px 2px 1px 2px;
}
QLabel#HintLabel {
    color: #8f929b;
    font-size: 10px;
}

QGroupBox {
    border: 1px solid #414149;
    border-radius: 2px;
    margin-top: 8px;
    padding: 6px 5px 5px 5px;
    background-color: #2c2c31;
    font-size: 10px;
    font-weight: 700;
    color: #bdbdc6;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 6px;
    padding: 0 3px;
}

/* === Compact Tabs (Modo Right Docks & Bottom Drawer) === */
QTabWidget::pane {
    border: 1px solid #1f1f23;
    border-top: none;
    background-color: #2e2e33;
}
QTabBar::tab {
    background-color: #252529;
    color: #9d9da6;
    padding: 3px 8px;
    border: 1px solid #1d1d21;
    border-bottom: none;
    margin-right: 1px;
    font-size: 10.5px;
    font-weight: 600;
    min-height: 17px;
}
QTabBar::tab:hover {
    background-color: #323238;
    color: #e4e4ea;
}
QTabBar::tab:selected {
    background-color: #34343a;
    color: #ffffff;
    border-top: 2px solid #f0821e;
}

/* === Item List (Modo) / Outliner (Maya) & Tool Pipe Table === */
QTreeWidget, QListWidget, QTableWidget {
    background-color: #252529;
    alternate-background-color: #29292e;
    border: 1px solid #3c3c43;
    color: #d2d2d8;
    font-size: 10.5px;
    outline: 0;
    gridline-color: #34343a;
}
QTreeWidget::item, QListWidget::item {
    padding: 2px 3px;
    min-height: 17px;
}
QTreeWidget::item:hover, QListWidget::item:hover {
    background-color: #353840;
}
QTreeWidget::item:selected, QListWidget::item:selected, QTableWidget::item:selected {
    background-color: #3b6ea5;
    color: #ffffff;
}
QHeaderView::section {
    background-color: #2b2b30;
    color: #a4a4ae;
    padding: 2px 5px;
    border: none;
    border-right: 1px solid #3a3a41;
    border-bottom: 1px solid #3a3a41;
    font-size: 10px;
    font-weight: 600;
}

/* === Compact Inputs, SpinBoxes (Maya Channel Box / Modo Haul Fields) & Combos === */
QLineEdit, QDoubleSpinBox, QSpinBox, QComboBox {
    background-color: #232327;
    color: #e2e2e8;
    border: 1px solid #44444d;
    border-radius: 2px;
    padding: 1px 4px;
    min-height: 18px;
    max-height: 20px;
    font-size: 10.5px;
}
QLineEdit:focus, QDoubleSpinBox:focus, QComboBox:focus {
    border-color: #f0821e;
}
QComboBox::drop-down {
    width: 14px;
    border-left: 1px solid #3c3c44;
}
QComboBox QAbstractItemView {
    background-color: #29292e;
    color: #d8d8de;
    selection-background-color: #3b6ea5;
    border: 1px solid #4d4d56;
    font-size: 10.5px;
}

/* === Compact Sliders (Maya + Modo) === */
QSlider::groove:horizontal {
    height: 3px;
    background: #1f1f23;
    border: 1px solid #3c3c44;
    border-radius: 1px;
}
QSlider::sub-page:horizontal {
    background: #5285a6;
    border-radius: 1px;
}
QSlider::handle:horizontal {
    background: #d8d8e0;
    border: 1px solid #222226;
    width: 9px;
    height: 11px;
    margin: -5px 0;
    border-radius: 2px;
}
QSlider::handle:horizontal:hover {
    background: #f0821e;
}

/* === Viewport Header Strip (Modo Minimal Top Bar) === */
QFrame#ViewportBar {
    background-color: #26262a;
    border-bottom: 1px solid #18181b;
    min-height: 22px;
    max-height: 22px;
}
QFrame#ViewportBar QComboBox, QFrame#ViewportBar QToolButton {
    min-height: 16px;
    max-height: 18px;
    font-size: 10px;
    padding: 0px 5px;
}

/* === Command History & Python Console === */
QPlainTextEdit {
    background-color: #1f1f23;
    color: #cfd2da;
    border: none;
    font-family: "JetBrains Mono", "Cascadia Code", "Consolas", monospace;
    font-size: 10.5px;
}

/* === Minimal Bottom Status Bar (20px) === */
QStatusBar {
    background-color: #242428;
    color: #b8b8c2;
    border-top: 1px solid #161619;
    font-size: 10.5px;
    min-height: 20px;
    max-height: 20px;
}
QStatusBar::item {
    border: none;
}
QStatusBar QLabel {
    background: transparent;
    color: #b8b8c2;
    padding: 0 6px;
    font-size: 10.5px;
}
QPushButton#BackendBadge {
    background-color: #d97218;
    color: #ffffff;
    border: none;
    border-radius: 0px;
    padding: 1px 8px;
    min-height: 18px;
    max-height: 20px;
    font-size: 10px;
    font-weight: 700;
}
QPushButton#BackendBadge:hover {
    background-color: #f0821e;
}

/* === Crisp 1-2px Splitters & Slim Scrollbars === */
QSplitter::handle {
    background-color: #19191c;
}
QSplitter::handle:horizontal {
    width: 2px;
}
QSplitter::handle:vertical {
    height: 2px;
}
QScrollBar:vertical {
    background: #232327;
    width: 8px;
}
QScrollBar::handle:vertical {
    background: #46464f;
    min-height: 20px;
    border-radius: 3px;
}
QScrollBar::handle:vertical:hover {
    background: #5f5f6b;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}
"""

# Backward-compatible alias
MAYA_VSCODE_QSS = MODO_MAYA_QSS
