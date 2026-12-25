#include "main_window.h"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("steam-manager");
    app.setApplicationDisplayName("Steam Account Manager");
    app.setOrganizationName("steam-manager");
    app.setStyle(QStyleFactory::create("Fusion"));

    // Proper dark palette so every widget and native dialog defaults to light-on-dark
    QPalette dark;
    dark.setColor(QPalette::Window, QColor("#11151d"));
    dark.setColor(QPalette::WindowText, QColor("#e6edf3"));
    dark.setColor(QPalette::Base, QColor("#0b0e14"));
    dark.setColor(QPalette::AlternateBase, QColor("#141923"));
    dark.setColor(QPalette::ToolTipBase, QColor("#18202e"));
    dark.setColor(QPalette::ToolTipText, QColor("#e6edf3"));
    dark.setColor(QPalette::Text, QColor("#e6edf3"));
    dark.setColor(QPalette::PlaceholderText, QColor("#5c677d"));
    dark.setColor(QPalette::Button, QColor("#18202e"));
    dark.setColor(QPalette::ButtonText, QColor("#e6edf3"));
    dark.setColor(QPalette::BrightText, QColor("#ffffff"));
    dark.setColor(QPalette::Link, QColor("#66c0f4"));
    dark.setColor(QPalette::Highlight, QColor("#1f6feb"));
    dark.setColor(QPalette::HighlightedText, QColor("#ffffff"));
    dark.setColor(QPalette::Disabled, QPalette::Text, QColor("#5c677d"));
    dark.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#5c677d"));
    app.setPalette(dark);

    MainWindow win;
    win.show();
    return app.exec();
}
