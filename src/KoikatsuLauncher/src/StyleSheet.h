#pragma once

#include <QString>

inline QString appStyleSheet() {
    return QStringLiteral(R"QSS(
* {
    font-family: "Inter", "Noto Sans", "Segoe UI", sans-serif;
}

QMainWindow, QDialog, QWidget#centralRoot {
    background-color: #13161f;
    color: #e6eaf2;
}

QLabel[stepState="active"] {
    background-color: #263659;
    color: #ffffff;
    border: 1px solid #5d87ff;
    border-radius: 9px;
    padding: 4px 10px;
    font-size: 11.5px;
    font-weight: 700;
}

QLabel[stepState="done"] {
    background-color: #15352b;
    color: #4ade80;
    border: 1px solid #225e48;
    border-radius: 9px;
    padding: 4px 10px;
    font-size: 11.5px;
    font-weight: 600;
}

QLabel[stepState="pending"] {
    background-color: #181c28;
    color: #77839c;
    border: 1px solid #252c3e;
    border-radius: 9px;
    padding: 4px 10px;
    font-size: 11.5px;
    font-weight: 600;
}

QFrame#headerCard, QFrame#card {
    background-color: #1a1f2c;
    border: 1px solid #283044;
    border-radius: 12px;
}

QFrame#nudgeBanner {
    background-color: #292117;
    border: 1px solid #785520;
    border-radius: 10px;
}

QLabel#gameTitle {
    font-size: 18px;
    font-weight: 700;
    color: #ffffff;
}

QLabel#mutedLabel {
    color: #96a0b5;
    font-size: 12px;
}

QLabel#sectionTitle {
    font-size: 12px;
    font-weight: 700;
    color: #9ba7c2;
    letter-spacing: 0.6px;
}

QLabel[pill="ok"] {
    background-color: #15352b;
    color: #4ade80;
    border: 1px solid #225e48;
    border-radius: 9px;
    padding: 2px 9px;
    font-size: 11px;
    font-weight: 600;
}

QLabel[pill="warn"] {
    background-color: #362814;
    color: #fbbf24;
    border: 1px solid #6b4c1c;
    border-radius: 9px;
    padding: 2px 9px;
    font-size: 11px;
    font-weight: 600;
}

QLabel[pill="info"] {
    background-color: #1b2842;
    color: #7cb3ff;
    border: 1px solid #2c4370;
    border-radius: 9px;
    padding: 2px 9px;
    font-size: 11px;
    font-weight: 600;
}

QLabel[pill="err"] {
    background-color: #3b1922;
    color: #f87171;
    border: 1px solid #742838;
    border-radius: 9px;
    padding: 2px 9px;
    font-size: 11px;
    font-weight: 600;
}

QTabWidget::pane {
    border: none;
    background: transparent;
    margin-top: 6px;
}

QTabBar::tab {
    background-color: #1a1f2c;
    color: #9aa5bc;
    border: 1px solid #283044;
    border-radius: 8px;
    padding: 7px 16px;
    margin-right: 6px;
    font-weight: 600;
    font-size: 13px;
}

QTabBar::tab:selected {
    background-color: #252d40;
    color: #ffffff;
    border: 1px solid #4c5d82;
}

QTabBar::tab:hover:!selected {
    background-color: #202636;
    color: #d6dceb;
}

QTabWidget#subTabs::pane {
    border: none;
    background: transparent;
    margin-top: 8px;
}

QTabWidget#subTabs QTabBar::tab {
    background-color: transparent;
    color: #8c97b0;
    border: none;
    border-bottom: 2px solid transparent;
    border-radius: 0px;
    padding: 6px 12px;
    margin-right: 8px;
    font-size: 12.5px;
    font-weight: 600;
}

QTabWidget#subTabs QTabBar::tab:selected {
    background-color: transparent;
    color: #ffffff;
    border: none;
    border-bottom: 2px solid #5d87ff;
}

QTabWidget#subTabs QTabBar::tab:hover:!selected {
    background-color: transparent;
    color: #d6dceb;
}

QFrame#segmentedGroup {
    background-color: #131722;
    border: 1px solid #2c354c;
    border-radius: 10px;
}

QPushButton#segmentBtn {
    background-color: transparent;
    color: #9ca7bf;
    border: none;
    border-radius: 7px;
    padding: 9px 14px;
    font-weight: 600;
    font-size: 13px;
}

QPushButton#segmentBtn:hover:!checked {
    color: #e6eaf2;
    background-color: #1e2436;
}

QPushButton#segmentBtn:checked {
    background-color: #364770;
    color: #ffffff;
}

QPushButton {
    background-color: #232a3b;
    color: #e6eaf2;
    border: 1px solid #354059;
    border-radius: 8px;
    padding: 7px 14px;
    font-weight: 600;
    font-size: 13px;
}

QPushButton:hover {
    background-color: #2c354a;
    border-color: #4b5b7d;
}

QPushButton:pressed {
    background-color: #1c2230;
}

QPushButton:disabled {
    background-color: #181c26;
    color: #5d667a;
    border-color: #232838;
}

QPushButton#modeBtn {
    padding: 8px 18px;
    font-weight: 600;
    border-radius: 8px;
}

QPushButton#modeBtn:checked {
    background-color: #3b4b75;
    border: 1px solid #6b8afd;
    color: #ffffff;
}

QPushButton#launchGameBtn {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #f04d8c, stop:1 #c72c72);
    border: 1px solid #ff79ad;
    color: #ffffff;
    border-radius: 10px;
    padding: 13px 20px;
    font-size: 15px;
    font-weight: 700;
}

QPushButton#launchGameBtn:hover {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #ff5e9c, stop:1 #d9387f);
}

QPushButton#launchGameBtn:pressed {
    background: #b52465;
}

QPushButton#launchGameBtn:disabled {
    background: #231e29;
    border-color: #332a3d;
    color: #6f6475;
}

QPushButton#launchStudioBtn {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #4f8cff, stop:1 #365fd9);
    border: 1px solid #7aaaff;
    color: #ffffff;
    border-radius: 10px;
    padding: 13px 20px;
    font-size: 15px;
    font-weight: 700;
}

QPushButton#launchStudioBtn:hover {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #639bff, stop:1 #446ee8);
}

QPushButton#launchStudioBtn:pressed {
    background: #2c4fb8;
}

QPushButton#launchStudioBtn:disabled {
    background: #1c2130;
    border-color: #283044;
    color: #5e6880;
}

QPushButton#launchUtilityBtn {
    background-color: #1f2738;
    border: 1px solid #354566;
    color: #dbe6ff;
    border-radius: 9px;
    padding: 9px 16px;
    font-size: 13.5px;
    font-weight: 600;
}

QPushButton#launchUtilityBtn:hover {
    background-color: #27324a;
    border-color: #4f6ca3;
    color: #ffffff;
}

QPushButton#launchUtilityBtn:pressed {
    background-color: #1a2130;
}

QPushButton#folderBtn {
    background-color: #161b28;
    border: 1px solid #2b354d;
    color: #e4eaf7;
    border-radius: 9px;
    padding: 10px 14px;
    text-align: left;
    font-size: 13px;
    font-weight: 600;
}

QPushButton#folderBtn:hover {
    background-color: #21293d;
    border-color: #4f6ca3;
    color: #ffffff;
}

QPushButton#folderBtn:pressed {
    background-color: #131722;
}

QPushButton#folderBtn:disabled {
    background-color: #141822;
    border-color: #202636;
    color: #545e73;
}

QPushButton#setupPrimaryBtn {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #10b981, stop:1 #059669);
    border: 1px solid #34d399;
    color: #ffffff;
    border-radius: 9px;
    padding: 10px 18px;
    font-size: 14px;
    font-weight: 700;
}

QPushButton#setupPrimaryBtn:hover {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #1ad093, stop:1 #0aa876);
}

QPushButton#setupPrimaryBtn:disabled {
    background: #1b2a25;
    border-color: #264037;
    color: #638277;
}

QPushButton#nudgeBtn {
    background-color: #d97706;
    border: 1px solid #f59e0b;
    color: #ffffff;
    border-radius: 7px;
    padding: 6px 12px;
    font-weight: 700;
    font-size: 12px;
}

QPushButton#nudgeBtn:hover {
    background-color: #ea860c;
}

QComboBox, QSpinBox, QLineEdit, QPlainTextEdit {
    background-color: #131722;
    color: #e6eaf2;
    border: 1px solid #2f384f;
    border-radius: 7px;
    padding: 6px 10px;
    font-size: 13px;
    selection-background-color: #4f8cff;
}

QComboBox:focus, QSpinBox:focus, QLineEdit:focus, QPlainTextEdit:focus {
    border-color: #5d87ff;
}

QComboBox::drop-down {
    border: none;
    width: 24px;
}

QComboBox QAbstractItemView {
    background-color: #1a1f2c;
    color: #e6eaf2;
    border: 1px solid #39445e;
    selection-background-color: #365fd9;
    outline: none;
}

QCheckBox, QRadioButton {
    spacing: 8px;
    color: #dce2ef;
    font-size: 13px;
}

QCheckBox::indicator, QRadioButton::indicator {
    width: 16px;
    height: 16px;
}

QProgressBar {
    background-color: #131722;
    border: 1px solid #2d364d;
    border-radius: 6px;
    height: 14px;
    text-align: center;
    color: #ffffff;
    font-size: 11px;
    font-weight: 600;
}

QProgressBar::chunk {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #10b981, stop:1 #3b82f6);
    border-radius: 5px;
}

QPlainTextEdit#logView {
    font-family: "JetBrains Mono", "Fira Code", "DejaVu Sans Mono", monospace;
    font-size: 11.5px;
    background-color: #0e1118;
    color: #c7d2e8;
    border: 1px solid #242b3d;
    border-radius: 8px;
}

QScrollArea {
    border: none;
    background: transparent;
}
)QSS");
}
