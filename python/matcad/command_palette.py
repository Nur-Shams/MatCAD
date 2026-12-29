"""VS Code-style Ctrl+Shift+P Command Palette for MatCAD."""

from __future__ import annotations

from dataclasses import dataclass
from typing import Callable

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QDialog,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QVBoxLayout,
)


@dataclass
class PaletteCommand:
    category: str
    title: str
    shortcut: str
    callback: Callable[[], None]

    @property
    def display_label(self) -> str:
        base = f"{self.category}: {self.title}"
        return f"{base}    [{self.shortcut}]" if self.shortcut else base


class CommandPaletteDialog(QDialog):
    """Fuzzy-searchable command palette modeled after VS Code's Ctrl+Shift+P."""

    def __init__(self, commands: list[PaletteCommand], parent=None) -> None:
        super().__init__(parent)
        self.setWindowTitle("Command Palette")
        self.setWindowFlags(Qt.WindowType.Popup | Qt.WindowType.FramelessWindowHint)
        self.setMinimumWidth(520)
        self.setMaximumHeight(380)
        self.setStyleSheet(
            """
            QDialog {
                background-color: #252526;
                border: 1px solid #007acc;
                border-radius: 5px;
            }
            QLineEdit {
                background-color: #3c3c3c;
                color: #ffffff;
                border: 1px solid #007acc;
                padding: 7px 10px;
                font-size: 13px;
            }
            QListWidget {
                background-color: #252526;
                border: none;
                font-size: 12.5px;
            }
            QListWidget::item {
                padding: 6px 10px;
            }
            QListWidget::item:selected {
                background-color: #094771;
                color: #ffffff;
            }
            """
        )

        self._all_commands = commands
        self._filtered: list[PaletteCommand] = []

        layout = QVBoxLayout(self)
        layout.setContentsMargins(8, 8, 8, 8)
        layout.setSpacing(6)

        self._input = QLineEdit(self)
        self._input.setPlaceholderText("> Type a command (e.g., Vulkan, DirectX, Sphere, 10M, Clay, Frame)...")
        self._input.textChanged.connect(self._update_filter)
        self._input.returnPressed.connect(self._trigger_selected)
        layout.addWidget(self._input)

        self._list = QListWidget(self)
        self._list.itemActivated.connect(lambda _: self._trigger_selected())
        self._list.itemClicked.connect(lambda _: self._trigger_selected())
        layout.addWidget(self._list)

        self._update_filter("")
        self._input.setFocus()

    def _update_filter(self, query: str) -> None:
        terms = [t.lower() for t in query.strip().split() if t]
        self._list.clear()
        self._filtered.clear()
        for cmd in self._all_commands:
            haystack = f"{cmd.category} {cmd.title} {cmd.shortcut}".lower()
            if all(t in haystack for t in terms):
                self._filtered.append(cmd)
                QListWidgetItem(cmd.display_label, self._list)
        if self._list.count() > 0:
            self._list.setCurrentRow(0)

    def _trigger_selected(self) -> None:
        row = self._list.currentRow()
        if 0 <= row < len(self._filtered):
            cmd = self._filtered[row]
            self.accept()
            cmd.callback()

    def keyPressEvent(self, event) -> None:
        if event.key() == Qt.Key.Key_Down:
            row = min(self._list.currentRow() + 1, self._list.count() - 1)
            self._list.setCurrentRow(row)
            return
        if event.key() == Qt.Key.Key_Up:
            row = max(self._list.currentRow() - 1, 0)
            self._list.setCurrentRow(row)
            return
        if event.key() == Qt.Key.Key_Escape:
            self.reject()
            return
        super().keyPressEvent(event)
