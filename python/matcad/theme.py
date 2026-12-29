"""Hybrid Autodesk Maya + VS Code Dark+ Qt 6.10.3 stylesheet."""

MAYA_VSCODE_QSS = """
/* === Global Base (VS Code Dark+ / Maya Charcoal) === */
QMainWindow, QDialog, QWidget {
    background-color: #1e1e1e;
    color: #d4d4d4;
    font-family: "Inter", "Segoe UI", "Noto Sans", sans-serif;
    font-size: 12px;
}

QMenuBar {
    background-color: #2c2c2d;
    color: #cccccc;
    border-bottom: 1px solid #141414;
    padding: 2px 4px;
}
QMenuBar::item {
    background: transparent;
    padding: 4px 9px;
    border-radius: 3px;
}
QMenuBar::item:selected {
    background-color: #3e3e42;
    color: #ffffff;
}
QMenu {
    background-color: #252526;
    color: #d4d4d4;
    border: 1px solid #454545;
    padding: 4px 0px;
}
QMenu::item {
    padding: 5px 26px 5px 16px;
}
QMenu::item:selected {
    background-color: #094771;
    color: #ffffff;
}
QMenu::separator {
    height: 1px;
    background: #3c3c3c;
    margin: 4px 8px;
}

/* === Maya-style Modeling Shelf === */
QToolBar#MayaShelf {
    background-color: #252526;
    border-bottom: 1px solid #141414;
    spacing: 3px;
    padding: 3px 5px;
}
QToolBar#MayaShelf QToolButton, QPushButton {
    background-color: #313134;
    color: #d8d8d8;
    border: 1px solid #424246;
    border-radius: 3px;
    padding: 3px 7px;
    min-height: 20px;
}
QToolBar#MayaShelf QToolButton:hover, QPushButton:hover {
    background-color: #3e3e42;
    border-color: #5a5a60;
    color: #ffffff;
}
QToolBar#MayaShelf QToolButton:checked, QPushButton:checked {
    background-color: #d96b18;
    border-color: #f58a2e;
    color: #ffffff;
    font-weight: 600;
}
QPushButton#PrimaryBtn {
    background-color: #0e639c;
    border-color: #1177bb;
    color: #ffffff;
    font-weight: 600;
}
QPushButton#PrimaryBtn:hover {
    background-color: #1177bb;
}

/* === VS Code Activity Bar (Far Left Rail) === */
QFrame#ActivityBar {
    background-color: #181818;
    border-right: 1px solid #2b2b2b;
    min-width: 46px;
    max-width: 46px;
}
QToolButton#ActivityBtn {
    background: transparent;
    color: #858585;
    border: none;
    border-left: 2px solid transparent;
    border-radius: 0px;
    padding: 10px 0px;
    font-size: 16px;
    min-width: 44px;
    min-height: 42px;
}
QToolButton#ActivityBtn:hover {
    color: #e0e0e0;
    background-color: #222224;
}
QToolButton#ActivityBtn:checked {
    color: #ffffff;
    border-left: 2px solid #f5821f;
    background-color: #252526;
}

/* === Sidebars & Dock Widgets (Maya Outliner / Channel Box) === */
QDockWidget {
    color: #cccccc;
    titlebar-close-icon: none;
    titlebar-normal-icon: none;
}
QDockWidget::title {
    background-color: #252526;
    border-bottom: 1px solid #333337;
    padding: 5px 10px;
    font-weight: 600;
    letter-spacing: 0.4px;
    text-transform: uppercase;
    font-size: 11px;
    color: #bbbbbb;
}

QFrame#SidePanel {
    background-color: #252526;
    border-right: 1px solid #141414;
}

QLabel#SectionHeader {
    color: #9e9e9e;
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 0.8px;
    text-transform: uppercase;
    padding: 6px 4px 2px 4px;
}

QGroupBox {
    border: 1px solid #343438;
    border-radius: 4px;
    margin-top: 10px;
    padding: 8px 6px 6px 6px;
    background-color: #232325;
    font-weight: 600;
    color: #c8c8c8;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 8px;
    padding: 0 4px;
    color: #e0e0e0;
}

/* === Maya Outliner Tree === */
QTreeWidget, QListWidget {
    background-color: #1e1e1e;
    alternate-background-color: #222224;
    border: 1px solid #333337;
    color: #d4d4d4;
    outline: 0;
}
QTreeWidget::item, QListWidget::item {
    padding: 4px 4px;
}
QTreeWidget::item:hover, QListWidget::item:hover {
    background-color: #2a2d2e;
}
QTreeWidget::item:selected, QListWidget::item:selected {
    background-color: #094771;
    color: #ffffff;
}
QHeaderView::section {
    background-color: #252526;
    color: #a8a8a8;
    padding: 4px 6px;
    border: none;
    border-bottom: 1px solid #333337;
    font-size: 11px;
}

/* === Channel Box Inputs & ComboBoxes === */
QLineEdit, QDoubleSpinBox, QSpinBox, QComboBox {
    background-color: #2d2d30;
    color: #e2e2e2;
    border: 1px solid #444448;
    border-radius: 3px;
    padding: 3px 6px;
    min-height: 20px;
}
QLineEdit:focus, QDoubleSpinBox:focus, QComboBox:focus {
    border-color: #007acc;
}
QComboBox QAbstractItemView {
    background-color: #252526;
    color: #d4d4d4;
    selection-background-color: #094771;
    border: 1px solid #454545;
}

/* === Sliders === */
QSlider::groove:horizontal {
    height: 4px;
    background: #3c3c3c;
    border-radius: 2px;
}
QSlider::sub-page:horizontal {
    background: #f5821f;
    border-radius: 2px;
}
QSlider::handle:horizontal {
    background: #e0e0e0;
    border: 1px solid #555555;
    width: 12px;
    height: 12px;
    margin: -4px 0;
    border-radius: 6px;
}

/* === Bottom VS Code Output & Script Console === */
QTabWidget::pane {
    border-top: 1px solid #333337;
    background-color: #1e1e1e;
}
QTabBar::tab {
    background-color: #252526;
    color: #969696;
    padding: 5px 14px;
    border: none;
    border-bottom: 2px solid transparent;
}
QTabBar::tab:selected {
    color: #ffffff;
    background-color: #1e1e1e;
    border-bottom: 2px solid #f5821f;
}
QPlainTextEdit {
    background-color: #19191b;
    color: #d4d4d4;
    border: none;
    font-family: "JetBrains Mono", "Cascadia Code", "Consolas", monospace;
    font-size: 11.5px;
}

/* === VS Code Status Bar === */
QStatusBar {
    background-color: #007acc;
    color: #ffffff;
    font-size: 11.5px;
    min-height: 22px;
}
QStatusBar::item {
    border: none;
}
QStatusBar QLabel {
    background: transparent;
    color: #ffffff;
    padding: 0 8px;
}
QPushButton#BackendBadge {
    background-color: #d96b18;
    color: #ffffff;
    border: none;
    border-radius: 0px;
    padding: 2px 10px;
    font-weight: 700;
}
QPushButton#BackendBadge:hover {
    background-color: #ef7c22;
}

/* === Splitter Handles === */
QSplitter::handle {
    background-color: #141414;
}
QSplitter::handle:horizontal {
    width: 2px;
}
QSplitter::handle:vertical {
    height: 2px;
}

/* === Scrollbars === */
QScrollBar:vertical {
    background: #1e1e1e;
    width: 10px;
}
QScrollBar::handle:vertical {
    background: #424245;
    min-height: 24px;
    border-radius: 4px;
}
QScrollBar::handle:vertical:hover {
    background: #5a5a60;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}
"""
