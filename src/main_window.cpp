#include "main_window.h"
#include "crypto.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialog>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMetaObject>
#include <QPainter>
#include <QStatusBar>
#include <QVBoxLayout>

#include <ctime>
#include <fstream>
#include <sstream>
#include <thread>

namespace {

QString formatDate(std::optional<int64_t> ts) {
    if (!ts.has_value() || *ts <= 0) return "—";
    return QDateTime::fromSecsSinceEpoch(*ts).toString("yyyy-MM-dd");
}

QString formatDateTime(std::optional<int64_t> ts) {
    if (!ts.has_value() || *ts <= 0) return "—";
    return QDateTime::fromSecsSinceEpoch(*ts).toString("yyyy-MM-dd HH:mm");
}

}  // namespace

// =============================================================================
// Custom smooth ToggleSwitch (replaces crooked QCheckBox)
// =============================================================================
ToggleSwitch::ToggleSwitch(QWidget* parent) : QAbstractButton(parent) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(36, 20);
}

void ToggleSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF trackRect(0.5, 0.5, width() - 1.0, height() - 1.0);
    QColor trackBg = isChecked() ? QColor("#1f6feb") : QColor("#212938");
    QColor trackBorder = isChecked() ? QColor("#388bfd") : QColor("#303b52");

    p.setPen(QPen(trackBorder, 1.0));
    p.setBrush(trackBg);
    p.drawRoundedRect(trackRect, height() / 2.0, height() / 2.0);

    const qreal margin = 3.0;
    const qreal knobSize = height() - margin * 2.0;
    const qreal knobX = isChecked() ? (width() - margin - knobSize) : margin;
    p.setPen(Qt::NoPen);
    p.setBrush(isChecked() ? QColor("#ffffff") : QColor("#8b949e"));
    p.drawEllipse(QRectF(knobX, margin, knobSize, knobSize));
}

// =============================================================================
// MainWindow
// =============================================================================
MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      vault_(),
      paths_(sm::detectSteamPaths()) {
    setWindowTitle("Steam Account Manager");
    resize(1160, 720);
    setMinimumSize(920, 560);

    setupUi();
    applyStyle();
    switchPage(0);
    refreshState();

    statusTimer_ = new QTimer(this);
    connect(statusTimer_, &QTimer::timeout, this, &MainWindow::pollSteamStatus);
    statusTimer_->start(3000);
}

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    auto* rootLayout = new QHBoxLayout(central);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // =========================================================================
    // LEFT SIDEBAR
    // =========================================================================
    auto* sidebar = new QFrame(central);
    sidebar->setObjectName("sidebar");
    sidebar->setFixedWidth(236);
    auto* sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(14, 18, 14, 14);
    sideLayout->setSpacing(6);

    auto* brandTitle = new QLabel("Steam Manager", sidebar);
    brandTitle->setObjectName("brandTitle");
    brandTitle->setContentsMargins(8, 0, 8, 12);
    sideLayout->addWidget(brandTitle);

    auto* navHeader = new QLabel("NAVIGATION", sidebar);
    navHeader->setObjectName("sectionLabel");
    sideLayout->addWidget(navHeader);

    auto makeNavBtn = [&](const QString& text) {
        auto* btn = new QPushButton(text, sidebar);
        btn->setObjectName("navButton");
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(38);
        return btn;
    };

    navVault_ = makeNavBtn("Vault");
    navLocal_ = makeNavBtn("Local Steam");
    navImport_ = makeNavBtn("Bulk Import");

    sideLayout->addWidget(navVault_);
    sideLayout->addWidget(navLocal_);
    sideLayout->addWidget(navImport_);

    sideLayout->addStretch(1);

    // Steam Control Card
    auto* steamCard = new QFrame(sidebar);
    steamCard->setObjectName("steamCard");
    auto* cardLayout = new QVBoxLayout(steamCard);
    cardLayout->setContentsMargins(12, 12, 12, 12);
    cardLayout->setSpacing(10);

    auto* statusRow = new QHBoxLayout();
    statusRow->setSpacing(8);
    steamDot_ = new QLabel("●", steamCard);
    steamDot_->setObjectName("steamDot");
    steamStatusLabel_ = new QLabel("Checking Steam...", steamCard);
    steamStatusLabel_->setObjectName("steamStatusText");
    statusRow->addWidget(steamDot_);
    statusRow->addWidget(steamStatusLabel_, 1);
    cardLayout->addLayout(statusRow);

    auto* toggleRow = new QHBoxLayout();
    toggleRow->setSpacing(8);
    auto* toggleLabel = new QLabel("Auto-restart Steam", steamCard);
    toggleLabel->setObjectName("toggleLabel");
    restartToggle_ = new ToggleSwitch(steamCard);
    restartToggle_->setChecked(true);
    toggleRow->addWidget(toggleLabel, 1);
    toggleRow->addWidget(restartToggle_);
    cardLayout->addLayout(toggleRow);

    auto* steamBtnRow = new QHBoxLayout();
    steamBtnRow->setSpacing(6);
    btnStartSteam_ = new QPushButton("Start", steamCard);
    btnStartSteam_->setObjectName("btnCardPrimary");
    btnStartSteam_->setCursor(Qt::PointingHandCursor);
    btnStopSteam_ = new QPushButton("Stop", steamCard);
    btnStopSteam_->setObjectName("btnCardDanger");
    btnStopSteam_->setCursor(Qt::PointingHandCursor);
    steamBtnRow->addWidget(btnStartSteam_, 1);
    steamBtnRow->addWidget(btnStopSteam_, 1);
    cardLayout->addLayout(steamBtnRow);

    btnRefresh_ = new QPushButton("Refresh Data", steamCard);
    btnRefresh_->setObjectName("btnGhost");
    btnRefresh_->setCursor(Qt::PointingHandCursor);
    cardLayout->addWidget(btnRefresh_);

    sideLayout->addWidget(steamCard);
    rootLayout->addWidget(sidebar);

    // =========================================================================
    // RIGHT CONTENT AREA
    // =========================================================================
    auto* contentWrap = new QWidget(central);
    contentWrap->setObjectName("contentArea");
    auto* contentLayout = new QVBoxLayout(contentWrap);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    pages_ = new QStackedWidget(contentWrap);

    // --- PAGE 0: VAULT ---
    {
        auto* page = new QWidget(pages_);
        auto* lay = new QVBoxLayout(page);
        lay->setContentsMargins(24, 20, 24, 16);
        lay->setSpacing(14);

        auto* header = new QHBoxLayout();
        auto* titleCol = new QVBoxLayout();
        titleCol->setSpacing(2);
        auto* h1 = new QLabel("NFA Vault", page);
        h1->setObjectName("pageTitle");
        auto* sub = new QLabel("Stored Steam refresh tokens with one-click Linux login", page);
        sub->setObjectName("pageSubtitle");
        titleCol->addWidget(h1);
        titleCol->addWidget(sub);

        btnAdd_ = new QPushButton("+ Add Account", page);
        btnAdd_->setObjectName("btnPrimary");
        btnAdd_->setCursor(Qt::PointingHandCursor);
        btnAdd_->setMinimumHeight(34);

        header->addLayout(titleCol);
        header->addStretch();
        header->addWidget(btnAdd_);
        lay->addLayout(header);

        vaultSearchEdit_ = new QLineEdit(page);
        vaultSearchEdit_->setPlaceholderText("Search by login, SteamID64, or note...");
        vaultSearchEdit_->setClearButtonEnabled(true);
        vaultSearchEdit_->setMinimumHeight(36);
        lay->addWidget(vaultSearchEdit_);

        vaultTable_ = new QTableWidget(0, 5, page);
        vaultTable_->setHorizontalHeaderLabels({"ACCOUNT", "STEAMID64", "NOTE", "TOKEN", "ACTIONS"});
        vaultTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        vaultTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        vaultTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        vaultTable_->verticalHeader()->setVisible(false);
        vaultTable_->verticalHeader()->setDefaultSectionSize(46);
        vaultTable_->setShowGrid(false);
        vaultTable_->setFocusPolicy(Qt::NoFocus);
        vaultTable_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        vaultTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
        vaultTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        vaultTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        vaultTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        vaultTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
        vaultTable_->setColumnWidth(0, 180);
        vaultTable_->setColumnWidth(4, 240);

        lay->addWidget(vaultTable_, 1);
        pages_->addWidget(page);
    }

    // --- PAGE 1: LOCAL STEAM ---
    {
        auto* page = new QWidget(pages_);
        auto* lay = new QVBoxLayout(page);
        lay->setContentsMargins(24, 20, 24, 16);
        lay->setSpacing(14);

        auto* header = new QHBoxLayout();
        auto* titleCol = new QVBoxLayout();
        titleCol->setSpacing(2);
        auto* h1 = new QLabel("Local Steam Accounts", page);
        h1->setObjectName("pageTitle");
        auto* sub = new QLabel("Accounts detected in loginusers.vdf and local.vdf ConnectCache", page);
        sub->setObjectName("pageSubtitle");
        titleCol->addWidget(h1);
        titleCol->addWidget(sub);

        btnExtract_ = new QPushButton("Extract Tokens to Vault", page);
        btnExtract_->setObjectName("btnSecondary");
        btnExtract_->setCursor(Qt::PointingHandCursor);
        btnExtract_->setMinimumHeight(34);

        header->addLayout(titleCol);
        header->addStretch();
        header->addWidget(btnExtract_);
        lay->addLayout(header);

        localSearchEdit_ = new QLineEdit(page);
        localSearchEdit_->setPlaceholderText("Filter local accounts by login, persona, or SteamID64...");
        localSearchEdit_->setClearButtonEnabled(true);
        localSearchEdit_->setMinimumHeight(36);
        lay->addWidget(localSearchEdit_);

        localTable_ = new QTableWidget(0, 6, page);
        localTable_->setHorizontalHeaderLabels({"ACCOUNT", "PERSONA", "STEAMID64", "CACHE TOKEN", "STATUS", "ACTIONS"});
        localTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        localTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        localTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        localTable_->verticalHeader()->setVisible(false);
        localTable_->verticalHeader()->setDefaultSectionSize(46);
        localTable_->setShowGrid(false);
        localTable_->setFocusPolicy(Qt::NoFocus);
        localTable_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        localTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
        localTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        localTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        localTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        localTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
        localTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
        localTable_->setColumnWidth(0, 175);
        localTable_->setColumnWidth(5, 138);

        lay->addWidget(localTable_, 1);
        pages_->addWidget(page);
    }

    // --- PAGE 2: BULK IMPORT ---
    {
        auto* page = new QWidget(pages_);
        auto* lay = new QVBoxLayout(page);
        lay->setContentsMargins(24, 20, 24, 16);
        lay->setSpacing(14);

        auto* header = new QHBoxLayout();
        auto* titleCol = new QVBoxLayout();
        titleCol->setSpacing(2);
        auto* h1 = new QLabel("Bulk Import NFA", page);
        h1->setObjectName("pageTitle");
        auto* sub = new QLabel("Paste one account per line (login----eyJ... or login:eyJ...) or load from a file", page);
        sub->setObjectName("pageSubtitle");
        titleCol->addWidget(h1);
        titleCol->addWidget(sub);

        btnLoadFile_ = new QPushButton("Load File...", page);
        btnLoadFile_->setObjectName("btnSecondary");
        btnLoadFile_->setCursor(Qt::PointingHandCursor);
        btnLoadFile_->setMinimumHeight(34);

        btnDoImport_ = new QPushButton("Import to Vault", page);
        btnDoImport_->setObjectName("btnPrimary");
        btnDoImport_->setCursor(Qt::PointingHandCursor);
        btnDoImport_->setMinimumHeight(34);

        header->addLayout(titleCol);
        header->addStretch();
        header->addWidget(btnLoadFile_);
        header->addWidget(btnDoImport_);
        lay->addLayout(header);

        importTextEdit_ = new QPlainTextEdit(page);
        importTextEdit_->setPlaceholderText(
            "# Lines starting with # are ignored\n"
            "account_one----eyAidHlwIjogIkpXVCIs...\n"
            "account_two:eyAidHlwIjogIkpXVCIs...");
        lay->addWidget(importTextEdit_, 1);

        importStatusLabel_ = new QLabel("Ready to import", page);
        importStatusLabel_->setObjectName("pageSubtitle");
        lay->addWidget(importStatusLabel_);

        pages_->addWidget(page);
    }

    contentLayout->addWidget(pages_, 1);

    // Bottom bar inside content area
    auto* footer = new QFrame(contentWrap);
    footer->setObjectName("footerBar");
    auto* footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(24, 7, 24, 7);
    statusLabel_ = new QLabel("Ready", footer);
    statusLabel_->setObjectName("footerStatus");
    pathsLabel_ = new QLabel(
        QString("Steam: %1").arg(QString::fromStdString(paths_.steam_dir.string())),
        footer);
    pathsLabel_->setObjectName("footerPath");
    footerLayout->addWidget(statusLabel_, 1);
    footerLayout->addWidget(pathsLabel_);
    contentLayout->addWidget(footer);

    rootLayout->addWidget(contentWrap, 1);
    setCentralWidget(central);
    statusBar()->hide();

    // Connections
    connect(navVault_, &QPushButton::clicked, this, [this]() { switchPage(0); });
    connect(navLocal_, &QPushButton::clicked, this, [this]() { switchPage(1); });
    connect(navImport_, &QPushButton::clicked, this, [this]() { switchPage(2); });

    connect(btnRefresh_, &QPushButton::clicked, this, &MainWindow::refreshState);
    connect(btnAdd_, &QPushButton::clicked, this, &MainWindow::onAddAccount);
    connect(btnExtract_, &QPushButton::clicked, this, &MainWindow::onExtractFromSteam);
    connect(btnStartSteam_, &QPushButton::clicked, this, &MainWindow::onStartSteam);
    connect(btnStopSteam_, &QPushButton::clicked, this, &MainWindow::onStopSteam);
    connect(btnLoadFile_, &QPushButton::clicked, this, &MainWindow::onLoadImportFile);
    connect(btnDoImport_, &QPushButton::clicked, this, &MainWindow::onRunBulkImport);

    connect(vaultSearchEdit_, &QLineEdit::textChanged, this, &MainWindow::filterVaultTable);
    connect(localSearchEdit_, &QLineEdit::textChanged, this, &MainWindow::filterLocalTable);
}

void MainWindow::applyStyle() {
    qApp->setStyleSheet(R"(
        QWidget {
            color: #e6edf3;
            font-family: "Inter", "Noto Sans", "Segoe UI", sans-serif;
            font-size: 13px;
        }
        QMainWindow, QDialog {
            background-color: #11151d;
        }
        QLabel {
            background-color: transparent;
            color: #e6edf3;
        }
        #sidebar {
            background-color: #0b0e14;
            border-right: 1px solid #1c2331;
        }
        #contentArea {
            background-color: #11151d;
        }
        #brandTitle {
            font-size: 16px;
            font-weight: 700;
            color: #f0f6fc;
            letter-spacing: -0.2px;
        }
        #sectionLabel {
            color: #5c677d;
            font-size: 10px;
            font-weight: 700;
            letter-spacing: 0.8px;
            padding: 6px 8px 2px 8px;
        }
        #navButton {
            text-align: left;
            padding: 8px 12px;
            border-radius: 7px;
            border: 1px solid transparent;
            background-color: transparent;
            color: #9ba7b4;
            font-weight: 500;
            font-size: 13px;
        }
        #navButton:hover {
            background-color: #141a24;
            color: #e6edf3;
        }
        #navButton:checked {
            background-color: #172233;
            color: #66c0f4;
            border: 1px solid #243652;
            font-weight: 600;
        }
        #steamCard {
            background-color: #111620;
            border: 1px solid #1e2636;
            border-radius: 10px;
        }
        #steamDot {
            font-size: 11px;
            color: #6e7681;
        }
        #steamStatusText {
            font-size: 12px;
            font-weight: 600;
            color: #c9d1d9;
        }
        #toggleLabel {
            font-size: 12px;
            color: #9ba7b4;
        }
        #pageTitle {
            font-size: 20px;
            font-weight: 700;
            color: #f0f6fc;
            letter-spacing: -0.3px;
        }
        #pageSubtitle {
            font-size: 12px;
            color: #7d8590;
        }
        #dialogTitle {
            font-size: 16px;
            font-weight: 700;
            color: #f0f6fc;
        }
        #dialogBody {
            font-size: 13px;
            color: #9ba7b4;
        }
        #fieldLabel {
            font-size: 12px;
            font-weight: 600;
            color: #9ba7b4;
        }
        #footerBar {
            background-color: #0d1017;
            border-top: 1px solid #1c2331;
        }
        #footerStatus {
            font-size: 12px;
            color: #8b949e;
        }
        #footerPath {
            font-size: 11px;
            color: #5c677d;
        }
        QLineEdit, QPlainTextEdit {
            background-color: #0b0e14;
            color: #e6edf3;
            border: 1px solid #212938;
            border-radius: 7px;
            padding: 7px 12px;
            selection-background-color: #24476e;
        }
        QLineEdit:focus, QPlainTextEdit:focus {
            border: 1px solid #4c9aff;
        }
        QTableWidget {
            background-color: #0d1118;
            color: #e6edf3;
            border: 1px solid #1c2331;
            border-radius: 8px;
            selection-background-color: #182334;
            selection-color: #ffffff;
            outline: none;
        }
        QTableWidget::item {
            padding: 4px 10px;
            border-bottom: 1px solid #161c27;
        }
        QTableWidget::item:hover {
            background-color: #131924;
        }
        QHeaderView::section {
            background-color: #111620;
            color: #6e7b8f;
            padding: 9px 10px;
            border: none;
            border-bottom: 1px solid #1e2636;
            font-weight: 700;
            font-size: 11px;
            letter-spacing: 0.5px;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 8px;
            margin: 2px 2px 2px 0px;
        }
        QScrollBar::handle:vertical {
            background: #263044;
            border-radius: 4px;
            min-height: 28px;
        }
        QScrollBar::handle:vertical:hover {
            background: #384663;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
            background: none;
            height: 0px;
        }
        QScrollBar:horizontal {
            background: transparent;
            height: 8px;
            margin: 0px 2px 2px 2px;
        }
        QScrollBar::handle:horizontal {
            background: #263044;
            border-radius: 4px;
            min-width: 28px;
        }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal,
        QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
            background: none;
            width: 0px;
        }
        QPushButton {
            padding: 6px 14px;
            border-radius: 6px;
            font-weight: 600;
            font-size: 12px;
            border: 1px solid transparent;
            background-color: #18202e;
            color: #e6edf3;
        }
        QPushButton:disabled {
            opacity: 0.45;
        }
        #btnPrimary {
            background-color: #1f6feb;
            color: #ffffff;
        }
        #btnPrimary:hover {
            background-color: #388bfd;
        }
        #btnDangerSolid {
            background-color: #da3633;
            color: #ffffff;
        }
        #btnDangerSolid:hover {
            background-color: #f85149;
        }
        #btnSecondary {
            background-color: #18202e;
            color: #d0d7de;
            border: 1px solid #2b364a;
        }
        #btnSecondary:hover {
            background-color: #212c3f;
            color: #ffffff;
        }
        #btnCardPrimary {
            background-color: #17273b;
            color: #66c0f4;
            border: 1px solid #254060;
            padding: 6px 8px;
        }
        #btnCardPrimary:hover {
            background-color: #1f6feb;
            color: #ffffff;
            border-color: #388bfd;
        }
        #btnCardDanger {
            background-color: #261619;
            color: #f85149;
            border: 1px solid #4d2226;
            padding: 6px 8px;
        }
        #btnCardDanger:hover {
            background-color: #da3633;
            color: #ffffff;
            border-color: #f85149;
        }
        #btnGhost {
            background-color: transparent;
            color: #8b949e;
            border: 1px solid #212938;
            padding: 5px 8px;
        }
        #btnGhost:hover {
            background-color: #18202e;
            color: #e6edf3;
        }
        #btnRowAccent {
            background-color: #162538;
            color: #66c0f4;
            border: 1px solid #243b57;
            padding: 4px 12px;
            font-size: 12px;
        }
        #btnRowAccent:hover {
            background-color: #1f6feb;
            color: #ffffff;
            border-color: #388bfd;
        }
        #btnRowGhost {
            background-color: transparent;
            color: #8b949e;
            border: 1px solid #232c3d;
            padding: 4px 9px;
            font-size: 12px;
        }
        #btnRowGhost:hover {
            background-color: #1b2333;
            color: #e6edf3;
            border-color: #354259;
        }
        #btnRowDanger {
            background-color: transparent;
            color: #6e7681;
            border: 1px solid transparent;
            padding: 4px 6px;
            font-size: 12px;
        }
        #btnRowDanger:hover {
            background-color: #33181b;
            color: #f85149;
            border-color: #5c2529;
        }
    )");
}

// =============================================================================
// Clean Custom Dialog Helpers (no retro Qt icons, crisp dark styling)
// =============================================================================
bool MainWindow::confirmDialog(
    const QString& title,
    const QString& message,
    const QString& confirmText,
    bool danger) {
    QDialog dlg(this);
    dlg.setWindowTitle(title);
    dlg.setFixedWidth(400);

    auto* lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(22, 20, 22, 18);
    lay->setSpacing(12);

    auto* titleLbl = new QLabel(title, &dlg);
    titleLbl->setObjectName("dialogTitle");
    auto* bodyLbl = new QLabel(message, &dlg);
    bodyLbl->setObjectName("dialogBody");
    bodyLbl->setWordWrap(true);

    lay->addWidget(titleLbl);
    lay->addWidget(bodyLbl);
    lay->addSpacing(6);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* btnCancel = new QPushButton("Cancel", &dlg);
    btnCancel->setObjectName("btnSecondary");
    btnCancel->setCursor(Qt::PointingHandCursor);
    btnCancel->setMinimumHeight(34);

    auto* btnConfirm = new QPushButton(confirmText, &dlg);
    btnConfirm->setObjectName(danger ? "btnDangerSolid" : "btnPrimary");
    btnConfirm->setCursor(Qt::PointingHandCursor);
    btnConfirm->setMinimumHeight(34);
    btnConfirm->setDefault(true);

    connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(btnConfirm, &QPushButton::clicked, &dlg, &QDialog::accept);

    btnRow->addWidget(btnCancel);
    btnRow->addWidget(btnConfirm);
    lay->addLayout(btnRow);

    return dlg.exec() == QDialog::Accepted;
}

void MainWindow::infoDialog(const QString& title, const QString& message, bool isError) {
    QDialog dlg(this);
    dlg.setWindowTitle(title);
    dlg.setMinimumWidth(400);

    auto* lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(22, 20, 22, 18);
    lay->setSpacing(12);

    auto* titleLbl = new QLabel(title, &dlg);
    titleLbl->setObjectName("dialogTitle");
    if (isError) {
        titleLbl->setStyleSheet("font-size: 16px; font-weight: 700; color: #f85149;");
    }
    auto* bodyLbl = new QLabel(message, &dlg);
    bodyLbl->setObjectName("dialogBody");
    bodyLbl->setWordWrap(true);

    lay->addWidget(titleLbl);
    lay->addWidget(bodyLbl);
    lay->addSpacing(6);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* btnOk = new QPushButton("OK", &dlg);
    btnOk->setObjectName("btnPrimary");
    btnOk->setCursor(Qt::PointingHandCursor);
    btnOk->setMinimumHeight(34);
    btnOk->setMinimumWidth(80);
    connect(btnOk, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(btnOk);
    lay->addLayout(btnRow);

    dlg.exec();
}

void MainWindow::switchPage(int index) {
    pages_->setCurrentIndex(index);
    navVault_->setChecked(index == 0);
    navLocal_->setChecked(index == 1);
    navImport_->setChecked(index == 2);
}

void MainWindow::pollSteamStatus() {
    bool running = sm::isSteamRunning();
    if (running) {
        steamDot_->setStyleSheet("font-size: 11px; color: #3fb950;");
        steamStatusLabel_->setText("Steam Running");
        steamStatusLabel_->setStyleSheet("font-size: 12px; font-weight: 600; color: #e6edf3;");
    } else {
        steamDot_->setStyleSheet("font-size: 11px; color: #6e7681;");
        steamStatusLabel_->setText("Steam Stopped");
        steamStatusLabel_->setStyleSheet("font-size: 12px; font-weight: 600; color: #8b949e;");
    }
}

void MainWindow::refreshState() {
    try {
        vaultAccounts_ = vault_.load();
        localAccounts_ = sm::listLocalAccounts(paths_);
        populateVaultTable();
        populateLocalTable();
        pollSteamStatus();

        navVault_->setText(QString("Vault   (%1)").arg(vaultAccounts_.size()));
        navLocal_->setText(QString("Local Steam   (%1)").arg(localAccounts_.size()));
    } catch (const std::exception& ex) {
        showStatus(QString("Failed to load state: %1").arg(ex.what()), true);
    }
}

void MainWindow::populateVaultTable() {
    vaultTable_->setRowCount(0);
    int64_t now = static_cast<int64_t>(std::time(nullptr));
    QFont monoFont("Monospace");
    monoFont.setStyleHint(QFont::TypeWriter);
    monoFont.setPointSize(9);

    for (const auto& acc : vaultAccounts_) {
        int row = vaultTable_->rowCount();
        vaultTable_->insertRow(row);

        QString login = QString::fromStdString(acc.account_name);
        QString steamId = acc.steam_id.has_value() ? QString::fromStdString(*acc.steam_id) : "—";
        QString note = QString::fromStdString(acc.note);

        bool expired = acc.expires_at.has_value() && (now >= *acc.expires_at);
        QString tokenStatus;
        if (!acc.expires_at.has_value()) {
            tokenStatus = "Unknown";
        } else if (expired) {
            tokenStatus = "Expired · " + formatDate(acc.expires_at);
        } else {
            tokenStatus = "Valid · " + formatDate(acc.expires_at);
        }

        auto* loginItem = new QTableWidgetItem(login);
        QFont boldFont = loginItem->font();
        boldFont.setBold(true);
        loginItem->setFont(boldFont);

        auto* sidItem = new QTableWidgetItem(steamId);
        sidItem->setFont(monoFont);
        sidItem->setForeground(QColor("#7d8590"));

        auto* noteItem = new QTableWidgetItem(note.isEmpty() ? "—" : note);
        if (note.isEmpty()) noteItem->setForeground(QColor("#484f58"));

        auto* statusItem = new QTableWidgetItem(tokenStatus);
        statusItem->setForeground(expired ? QColor("#f85149") : QColor("#3fb950"));

        vaultTable_->setItem(row, 0, loginItem);
        vaultTable_->setItem(row, 1, sidItem);
        vaultTable_->setItem(row, 2, noteItem);
        vaultTable_->setItem(row, 3, statusItem);

        auto* cell = new QWidget(vaultTable_);
        auto* lay = new QHBoxLayout(cell);
        lay->setContentsMargins(4, 4, 8, 4);
        lay->setSpacing(6);

        auto* btnLogin = new QPushButton("Login", cell);
        btnLogin->setObjectName("btnRowAccent");
        btnLogin->setCursor(Qt::PointingHandCursor);

        auto* btnCopy = new QPushButton("Copy", cell);
        btnCopy->setObjectName("btnRowGhost");
        btnCopy->setToolTip("Copy login----token to clipboard");
        btnCopy->setCursor(Qt::PointingHandCursor);

        auto* btnNote = new QPushButton("Note", cell);
        btnNote->setObjectName("btnRowGhost");
        btnNote->setCursor(Qt::PointingHandCursor);

        auto* btnDel = new QPushButton("✕", cell);
        btnDel->setObjectName("btnRowDanger");
        btnDel->setToolTip("Remove from vault");
        btnDel->setCursor(Qt::PointingHandCursor);
        btnDel->setFixedWidth(28);

        connect(btnLogin, &QPushButton::clicked, this, [this, login]() { loginVaultAccount(login); });
        connect(btnCopy, &QPushButton::clicked, this, [this, login]() { copyNfaToClipboard(login); });
        connect(btnNote, &QPushButton::clicked, this, [this, login, note]() { editVaultNote(login, note); });
        connect(btnDel, &QPushButton::clicked, this, [this, login]() { deleteVaultAccount(login); });

        lay->addWidget(btnLogin);
        lay->addWidget(btnCopy);
        lay->addWidget(btnNote);
        lay->addWidget(btnDel);
        vaultTable_->setCellWidget(row, 4, cell);
    }

    filterVaultTable(vaultSearchEdit_->text());
}

void MainWindow::populateLocalTable() {
    localTable_->setRowCount(0);
    QFont monoFont("Monospace");
    monoFont.setStyleHint(QFont::TypeWriter);
    monoFont.setPointSize(9);

    for (const auto& acc : localAccounts_) {
        int row = localTable_->rowCount();
        localTable_->insertRow(row);

        QString login = QString::fromStdString(acc.account_name);
        auto* loginItem = new QTableWidgetItem(login);
        QFont boldFont = loginItem->font();
        boldFont.setBold(true);
        loginItem->setFont(boldFont);

        auto* personaItem = new QTableWidgetItem(QString::fromStdString(acc.persona_name));
        personaItem->setForeground(QColor("#c9d1d9"));

        auto* sidItem = new QTableWidgetItem(QString::fromStdString(acc.steam_id));
        sidItem->setFont(monoFont);
        sidItem->setForeground(QColor("#7d8590"));

        QString tokStr = acc.token_decryptable ? "Decrypted"
                         : (acc.has_token ? "Encrypted" : "None");
        auto* tokItem = new QTableWidgetItem(tokStr);
        tokItem->setForeground(acc.token_decryptable ? QColor("#3fb950")
                               : (acc.has_token ? QColor("#d29922") : QColor("#484f58")));

        QString stateStr = acc.most_recent ? "Active" : "—";
        auto* stateItem = new QTableWidgetItem(stateStr);
        if (acc.most_recent) {
            stateItem->setForeground(QColor("#66c0f4"));
            stateItem->setFont(boldFont);
        } else {
            stateItem->setForeground(QColor("#484f58"));
        }

        localTable_->setItem(row, 0, loginItem);
        localTable_->setItem(row, 1, personaItem);
        localTable_->setItem(row, 2, sidItem);
        localTable_->setItem(row, 3, tokItem);
        localTable_->setItem(row, 4, stateItem);

        auto* cell = new QWidget(localTable_);
        auto* lay = new QHBoxLayout(cell);
        lay->setContentsMargins(4, 4, 8, 4);
        lay->setSpacing(6);

        QString steamIdStr = QString::fromStdString(acc.steam_id);
        auto* btnSwitch = new QPushButton("Switch", cell);
        btnSwitch->setObjectName("btnRowAccent");
        btnSwitch->setCursor(Qt::PointingHandCursor);
        connect(btnSwitch, &QPushButton::clicked, this, [this, login]() {
            switchLocalAccountAction(login);
        });

        auto* btnDel = new QPushButton("✕", cell);
        btnDel->setObjectName("btnRowDanger");
        btnDel->setToolTip("Remove from local Steam");
        btnDel->setCursor(Qt::PointingHandCursor);
        btnDel->setFixedWidth(28);
        connect(btnDel, &QPushButton::clicked, this, [this, steamIdStr, login]() {
            deleteLocalAccount(steamIdStr, login);
        });

        lay->addWidget(btnSwitch);
        lay->addWidget(btnDel);
        localTable_->setCellWidget(row, 5, cell);
    }

    filterLocalTable(localSearchEdit_->text());
}

void MainWindow::filterVaultTable(const QString& text) {
    QString q = text.trimmed().toLower();
    for (int row = 0; row < vaultTable_->rowCount(); ++row) {
        if (q.isEmpty()) {
            vaultTable_->setRowHidden(row, false);
            continue;
        }
        bool match = false;
        for (int col = 0; col <= 2; ++col) {
            if (auto* it = vaultTable_->item(row, col)) {
                if (it->text().toLower().contains(q)) {
                    match = true;
                    break;
                }
            }
        }
        vaultTable_->setRowHidden(row, !match);
    }
}

void MainWindow::filterLocalTable(const QString& text) {
    QString q = text.trimmed().toLower();
    for (int row = 0; row < localTable_->rowCount(); ++row) {
        if (q.isEmpty()) {
            localTable_->setRowHidden(row, false);
            continue;
        }
        bool match = false;
        for (int col = 0; col <= 2; ++col) {
            if (auto* it = localTable_->item(row, col)) {
                if (it->text().toLower().contains(q)) {
                    match = true;
                    break;
                }
            }
        }
        localTable_->setRowHidden(row, !match);
    }
}

void MainWindow::onAddAccount() {
    QDialog dlg(this);
    dlg.setWindowTitle("Add Account");
    dlg.setFixedWidth(480);

    auto* layout = new QVBoxLayout(&dlg);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(12);

    auto* titleLbl = new QLabel("Add NFA Account", &dlg);
    titleLbl->setObjectName("dialogTitle");
    layout->addWidget(titleLbl);

    auto addField = [&](const QString& labelText, const QString& placeholder) {
        auto* wrap = new QVBoxLayout();
        wrap->setSpacing(4);
        auto* lbl = new QLabel(labelText, &dlg);
        lbl->setObjectName("fieldLabel");
        auto* edit = new QLineEdit(&dlg);
        edit->setPlaceholderText(placeholder);
        edit->setMinimumHeight(34);
        wrap->addWidget(lbl);
        wrap->addWidget(edit);
        layout->addLayout(wrap);
        return edit;
    };

    auto* nfaEdit = addField("NFA String", "login----eyJ... or login:eyJ... (auto-normalized)");
    auto* loginEdit = addField("Steam Login (optional if in NFA string)", "AccountName");
    auto* tokenEdit = addField("JWT Token (optional if in NFA string)", "eyJ...");
    auto* noteEdit = addField("Note", "e.g. main, smurf, CS2...");

    auto* previewLabel = new QLabel("Paste an NFA string or JWT refresh token", &dlg);
    previewLabel->setStyleSheet("color: #7d8590; font-size: 12px; padding-top: 2px;");
    previewLabel->setWordWrap(true);
    layout->addWidget(previewLabel);

    auto updatePreview = [&]() {
        QString curText = nfaEdit->text();
        std::string normalized = sm::normalizeNfaInput(curText.toStdString());
        if (normalized != curText.toStdString()) {
            nfaEdit->blockSignals(true);
            nfaEdit->setText(QString::fromStdString(normalized));
            nfaEdit->blockSignals(false);
        }

        std::string raw = nfaEdit->text().trimmed().toStdString();
        if (raw.empty()) raw = tokenEdit->text().trimmed().toStdString();
        if (raw.empty()) {
            previewLabel->setText("Paste an NFA string or JWT refresh token");
            previewLabel->setStyleSheet("color: #7d8590; font-size: 12px; padding-top: 2px;");
            return;
        }
        try {
            auto [parsedLogin, parsedToken] = sm::parseNfaString(raw);
            auto jwt = sm::parseJwt(parsedToken);
            QString l = parsedLogin.has_value() ? QString::fromStdString(*parsedLogin)
                                                : loginEdit->text().trimmed();
            QString sid = jwt.steam_id.has_value() ? QString::fromStdString(*jwt.steam_id) : "—";
            QString exp = formatDateTime(jwt.expires_at);
            previewLabel->setText(QString("Valid  ·  Login: %1  ·  SteamID: %2  ·  Exp: %3")
                                      .arg(l.isEmpty() ? "(enter login)" : l, sid, exp));
            previewLabel->setStyleSheet("color: #3fb950; font-size: 12px; padding-top: 2px;");
        } catch (const std::exception& ex) {
            previewLabel->setText(QString("Invalid: %1").arg(ex.what()));
            previewLabel->setStyleSheet("color: #f85149; font-size: 12px; padding-top: 2px;");
        }
    };

    connect(nfaEdit, &QLineEdit::textChanged, &dlg, updatePreview);
    connect(loginEdit, &QLineEdit::textChanged, &dlg, updatePreview);
    connect(tokenEdit, &QLineEdit::textChanged, &dlg, updatePreview);

    layout->addSpacing(4);
    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* btnCancel = new QPushButton("Cancel", &dlg);
    btnCancel->setObjectName("btnSecondary");
    btnCancel->setCursor(Qt::PointingHandCursor);
    btnCancel->setMinimumHeight(34);

    auto* btnSave = new QPushButton("Save Account", &dlg);
    btnSave->setObjectName("btnPrimary");
    btnSave->setCursor(Qt::PointingHandCursor);
    btnSave->setMinimumHeight(34);
    btnSave->setDefault(true);

    connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(btnSave, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(btnCancel);
    btnRow->addWidget(btnSave);
    layout->addLayout(btnRow);

    if (dlg.exec() != QDialog::Accepted) return;

    try {
        std::string rawNfa = nfaEdit->text().trimmed().toStdString();
        std::string login = loginEdit->text().trimmed().toStdString();
        std::string token = tokenEdit->text().trimmed().toStdString();
        std::string note = noteEdit->text().trimmed().toStdString();

        if (!rawNfa.empty()) {
            auto [pLogin, pToken] = sm::parseNfaString(rawNfa);
            if (login.empty() && pLogin.has_value()) login = *pLogin;
            if (token.empty()) token = pToken;
        }
        if (token.empty()) throw std::runtime_error("Please enter an NFA string or JWT token.");
        if (login.empty()) throw std::runtime_error("Please enter the Steam login (AccountName).");

        auto saved = vault_.upsert(login, token, note);
        refreshState();
        showStatus(QString("Saved '%1' to vault").arg(QString::fromStdString(saved.account_name)));
    } catch (const std::exception& ex) {
        infoDialog("Failed to Add Account", ex.what(), true);
    }
}

void MainWindow::onLoadImportFile() {
    QString filePath = QFileDialog::getOpenFileName(
        this, "Select NFA list file", "", "Text files (*.txt);;All files (*)");
    if (filePath.isEmpty()) return;
    std::ifstream in(filePath.toStdString());
    if (!in) {
        showStatus("Could not open selected file", true);
        return;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    importTextEdit_->setPlainText(QString::fromStdString(ss.str()));
    importStatusLabel_->setText(QString("Loaded file: %1").arg(filePath));
}

void MainWindow::onRunBulkImport() {
    QStringList lines = importTextEdit_->toPlainText().split('\n');
    int added = 0;
    int failed = 0;
    QStringList errors;

    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines[i].trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        try {
            auto [login, token] = sm::parseNfaString(line.toStdString());
            if (!login.has_value() || login->empty()) {
                throw std::runtime_error("missing login");
            }
            vault_.upsert(*login, token);
            ++added;
        } catch (const std::exception& ex) {
            ++failed;
            errors.append(QString("Line %1: %2").arg(i + 1).arg(ex.what()));
        }
    }

    refreshState();
    QString summary = QString("Import complete: %1 added, %2 failed").arg(added).arg(failed);
    importStatusLabel_->setText(summary);
    showStatus(summary, failed > 0 && added == 0);
    if (added > 0 && failed == 0) {
        importTextEdit_->clear();
        switchPage(0);
    } else if (!errors.isEmpty()) {
        infoDialog("Import Report", summary + "\n\n" + errors.mid(0, 15).join("\n"), failed > 0 && added == 0);
    }
}

void MainWindow::onExtractFromSteam() {
    try {
        auto extracted = sm::extractLocalTokens(paths_);
        for (const auto& [accName, sid, tok] : extracted) {
            vault_.upsert(accName, tok, "from local Steam");
        }
        refreshState();
        showStatus(QString("Extracted %1 token(s) from local Steam into vault").arg(extracted.size()));
    } catch (const std::exception& ex) {
        showStatus(QString("Extract failed: %1").arg(ex.what()), true);
    }
}

void MainWindow::onStartSteam() {
    if (busy_.load()) return;
    setBusy(true, "Starting Steam...");
    std::thread([this]() {
        QString err;
        try {
            sm::startSteam();
        } catch (const std::exception& ex) {
            err = ex.what();
        }
        QMetaObject::invokeMethod(this, [this, err]() {
            setBusy(false);
            if (!err.isEmpty()) {
                showStatus("Failed to start Steam: " + err, true);
            } else {
                showStatus("Steam launched");
            }
            pollSteamStatus();
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::onStopSteam() {
    if (busy_.load()) return;
    setBusy(true, "Stopping Steam...");
    std::thread([this]() {
        QString err;
        try {
            sm::stopSteam();
        } catch (const std::exception& ex) {
            err = ex.what();
        }
        QMetaObject::invokeMethod(this, [this, err]() {
            setBusy(false);
            if (!err.isEmpty()) {
                showStatus("Failed to stop Steam: " + err, true);
            } else {
                showStatus("Steam stopped");
            }
            pollSteamStatus();
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::loginVaultAccount(const QString& accountName) {
    if (busy_.load()) return;
    auto accOpt = vault_.get(accountName.toStdString());
    if (!accOpt.has_value()) {
        showStatus("Account not found in vault", true);
        return;
    }

    bool restart = restartToggle_->isChecked();
    auto acc = *accOpt;
    auto pathsCopy = paths_;
    setBusy(true, QString("Logging in as '%1'...").arg(accountName));

    std::thread([this, acc, pathsCopy, restart]() {
        QString err;
        QString steamId;
        try {
            if (restart && sm::isSteamRunning()) {
                sm::stopSteam();
            }
            auto [sid, cacheKey] = sm::injectAccountToken(pathsCopy, acc.account_name, acc.refresh_token);
            steamId = QString::fromStdString(sid);
            if (restart) {
                sm::startSteam();
            }
        } catch (const std::exception& ex) {
            err = ex.what();
        }

        QMetaObject::invokeMethod(this, [this, acc, steamId, err, restart]() {
            setBusy(false);
            if (!err.isEmpty()) {
                showStatus("Login failed: " + err, true);
                infoDialog("Login Error", err, true);
            } else {
                showStatus(QString("Injected token for '%1' (%2)%3")
                               .arg(QString::fromStdString(acc.account_name),
                                    steamId,
                                    restart ? " — Steam started" : ""));
                refreshState();
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::copyNfaToClipboard(const QString& accountName) {
    auto accOpt = vault_.get(accountName.toStdString());
    if (!accOpt.has_value()) {
        showStatus("Account not found", true);
        return;
    }
    QString nfa = QString::fromStdString(accOpt->account_name + "----" + accOpt->refresh_token);
    QApplication::clipboard()->setText(nfa);
    showStatus(QString("Copied NFA string for '%1' to clipboard").arg(accountName));
}

void MainWindow::editVaultNote(const QString& accountName, const QString& currentNote) {
    QDialog dlg(this);
    dlg.setWindowTitle("Edit Note");
    dlg.setFixedWidth(400);

    auto* lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(22, 20, 22, 18);
    lay->setSpacing(12);

    auto* titleLbl = new QLabel(QString("Note for %1").arg(accountName), &dlg);
    titleLbl->setObjectName("dialogTitle");
    auto* noteEdit = new QLineEdit(currentNote, &dlg);
    noteEdit->setPlaceholderText("Enter a note...");
    noteEdit->setMinimumHeight(34);
    noteEdit->selectAll();

    lay->addWidget(titleLbl);
    lay->addWidget(noteEdit);
    lay->addSpacing(4);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* btnCancel = new QPushButton("Cancel", &dlg);
    btnCancel->setObjectName("btnSecondary");
    btnCancel->setCursor(Qt::PointingHandCursor);
    btnCancel->setMinimumHeight(34);
    auto* btnSave = new QPushButton("Save", &dlg);
    btnSave->setObjectName("btnPrimary");
    btnSave->setCursor(Qt::PointingHandCursor);
    btnSave->setMinimumHeight(34);
    btnSave->setDefault(true);

    connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(btnSave, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(btnCancel);
    btnRow->addWidget(btnSave);
    lay->addLayout(btnRow);

    if (dlg.exec() != QDialog::Accepted) return;

    if (vault_.updateNote(accountName.toStdString(), noteEdit->text().toStdString())) {
        refreshState();
        showStatus(QString("Updated note for '%1'").arg(accountName));
    }
}

void MainWindow::deleteVaultAccount(const QString& accountName) {
    if (!confirmDialog(
            "Remove Account",
            QString("Remove '%1' from the vault? This only deletes the saved token locally.").arg(accountName),
            "Remove",
            true)) {
        return;
    }

    if (vault_.remove(accountName.toStdString())) {
        refreshState();
        showStatus(QString("Removed '%1' from vault").arg(accountName));
    }
}

void MainWindow::switchLocalAccountAction(const QString& accountName) {
    if (busy_.load()) return;
    bool restart = restartToggle_->isChecked();
    auto pathsCopy = paths_;
    std::string accStr = accountName.toStdString();

    setBusy(true, QString("Switching to '%1'...").arg(accountName));
    std::thread([this, accStr, pathsCopy, restart]() {
        QString err;
        try {
            if (restart && sm::isSteamRunning()) {
                sm::stopSteam();
            }
            sm::switchLocalAccount(pathsCopy, accStr);
            if (restart) {
                sm::startSteam();
            }
        } catch (const std::exception& ex) {
            err = ex.what();
        }
        QMetaObject::invokeMethod(this, [this, accStr, err, restart]() {
            setBusy(false);
            if (!err.isEmpty()) {
                showStatus("Switch failed: " + err, true);
                infoDialog("Switch Error", err, true);
            } else {
                showStatus(QString("Switched to '%1'%2")
                               .arg(QString::fromStdString(accStr),
                                    restart ? " — Steam started" : ""));
                refreshState();
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::deleteLocalAccount(const QString& steamId, const QString& accountName) {
    if (busy_.load()) return;

    QString display = accountName.isEmpty() ? steamId : QString("%1 (%2)").arg(accountName, steamId);
    if (!confirmDialog(
            "Remove Local Steam Account",
            QString("Remove %1 from local Steam files (loginusers.vdf, local.vdf, config.vdf)?").arg(display),
            "Remove",
            true)) {
        return;
    }

    auto pathsCopy = paths_;
    std::string sidStr = steamId.toStdString();
    std::string accStr = accountName.toStdString();
    bool stopIfRunning = restartToggle_->isChecked();

    setBusy(true, QString("Removing '%1' from local Steam...").arg(display));
    std::thread([this, pathsCopy, sidStr, accStr, display, stopIfRunning]() {
        QString err;
        bool removed = false;
        try {
            if (stopIfRunning && sm::isSteamRunning()) {
                sm::stopSteam();
            }
            removed = sm::removeLocalAccount(pathsCopy, sidStr, accStr);
        } catch (const std::exception& ex) {
            err = ex.what();
        }
        QMetaObject::invokeMethod(this, [this, err, removed, display]() {
            setBusy(false);
            if (!err.isEmpty()) {
                showStatus("Remove failed: " + err, true);
                infoDialog("Remove Error", err, true);
            } else if (removed) {
                refreshState();
                showStatus(QString("Removed '%1' from local Steam").arg(display));
            } else {
                showStatus(QString("Account '%1' was not found in local Steam files").arg(display), true);
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::setBusy(bool busy, const QString& message) {
    busy_.store(busy);
    btnStartSteam_->setEnabled(!busy);
    btnStopSteam_->setEnabled(!busy);
    btnExtract_->setEnabled(!busy);
    btnRefresh_->setEnabled(!busy);
    btnAdd_->setEnabled(!busy);
    btnDoImport_->setEnabled(!busy);
    vaultTable_->setEnabled(!busy);
    localTable_->setEnabled(!busy);
    if (!message.isEmpty()) {
        showStatus(message, false);
    }
}

void MainWindow::showStatus(const QString& message, bool isError) {
    statusLabel_->setStyleSheet(isError
        ? "font-size: 12px; color: #f85149; font-weight: 600;"
        : "font-size: 12px; color: #8b949e;");
    statusLabel_->setText(message);
}
