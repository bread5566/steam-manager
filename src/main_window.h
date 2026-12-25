#pragma once

#include "steam_files.h"
#include "vault.h"

#include <QAbstractButton>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>

#include <atomic>
#include <vector>

class ToggleSwitch : public QAbstractButton {
    Q_OBJECT

public:
    explicit ToggleSwitch(QWidget* parent = nullptr);
    QSize sizeHint() const override { return QSize(36, 20); }

protected:
    void paintEvent(QPaintEvent* event) override;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;

private slots:
    void refreshState();
    void pollSteamStatus();
    void switchPage(int index);
    void filterVaultTable(const QString& text);
    void filterLocalTable(const QString& text);

    void onAddAccount();
    void onRunBulkImport();
    void onLoadImportFile();
    void onExtractFromSteam();
    void onStartSteam();
    void onStopSteam();

private:
    void setupUi();
    void applyStyle();
    void populateVaultTable();
    void populateLocalTable();

    bool confirmDialog(const QString& title, const QString& message, const QString& confirmText, bool danger = false);
    void infoDialog(const QString& title, const QString& message, bool isError = false);

    void loginVaultAccount(const QString& accountName);
    void copyNfaToClipboard(const QString& accountName);
    void editVaultNote(const QString& accountName, const QString& currentNote);
    void deleteVaultAccount(const QString& accountName);
    void switchLocalAccountAction(const QString& accountName);
    void deleteLocalAccount(const QString& steamId, const QString& accountName);

    void setBusy(bool busy, const QString& message = {});
    void showStatus(const QString& message, bool isError = false);

    sm::AccountVault vault_;
    sm::SteamPaths paths_;
    std::vector<sm::VaultAccount> vaultAccounts_;
    std::vector<sm::LocalSteamAccount> localAccounts_;
    std::atomic<bool> busy_{false};

    // Sidebar nav
    QPushButton* navVault_ = nullptr;
    QPushButton* navLocal_ = nullptr;
    QPushButton* navImport_ = nullptr;

    // Sidebar Steam controls
    QLabel* steamDot_ = nullptr;
    QLabel* steamStatusLabel_ = nullptr;
    ToggleSwitch* restartToggle_ = nullptr;
    QPushButton* btnStartSteam_ = nullptr;
    QPushButton* btnStopSteam_ = nullptr;
    QPushButton* btnRefresh_ = nullptr;

    // Stacked pages
    QStackedWidget* pages_ = nullptr;

    // Page 0: Vault
    QLineEdit* vaultSearchEdit_ = nullptr;
    QPushButton* btnAdd_ = nullptr;
    QTableWidget* vaultTable_ = nullptr;

    // Page 1: Local Steam
    QLineEdit* localSearchEdit_ = nullptr;
    QPushButton* btnExtract_ = nullptr;
    QTableWidget* localTable_ = nullptr;

    // Page 2: Bulk Import
    QPlainTextEdit* importTextEdit_ = nullptr;
    QPushButton* btnLoadFile_ = nullptr;
    QPushButton* btnDoImport_ = nullptr;
    QLabel* importStatusLabel_ = nullptr;

    // Status bar
    QLabel* statusLabel_ = nullptr;
    QLabel* pathsLabel_ = nullptr;
    QTimer* statusTimer_ = nullptr;
};
