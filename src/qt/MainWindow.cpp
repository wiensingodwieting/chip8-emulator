#include "MainWindow.hpp"
#include "Debugger.hpp"
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTemporaryDir>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QDateTime>
#include <QUrl>
#include <algorithm>
#include <array>
#include <cmath>
namespace {
    constexpr std::array<Chip8Profile, 4> Profiles{Chip8Profile::Modern, Chip8Profile::Original, Chip8Profile::SuperChip, Chip8Profile::XoChip};
    constexpr std::array<const char*, 4> ProfileNames{"Modern CHIP-8", "Original CHIP-8", "SUPER-CHIP", "XO-CHIP"};
    constexpr std::array<const char*, 4> PaletteNames{"Classic", "Matrix", "Game Boy", "Cyberpunk"};
    constexpr std::array<std::array<QRgb, 4>, 4> Palettes{{ {0xff101216, 0xfff0f1ee, 0xff88aaff, 0xffffffff}, {0xff001a08, 0xff00ff41, 0xff007e20, 0xffc7ff8f}, {0xff0f380f, 0xff9bbc0f, 0xff306230, 0xff8bac0f}, {0xff10002b, 0xffff2bd6, 0xff1fdbff, 0xfffff7b7}}};
    constexpr std::array<int, 16> KeyMap{Qt::Key_X, Qt::Key_1, Qt::Key_2, Qt::Key_3, Qt::Key_Q, Qt::Key_W, Qt::Key_E, Qt::Key_A, Qt::Key_S, Qt::Key_D, Qt::Key_Z, Qt::Key_C, Qt::Key_4, Qt::Key_R, Qt::Key_F, Qt::Key_V};
    int profileIndex(Chip8Profile p) {
        auto found = std::find(Profiles.begin(), Profiles.end(), p);
        return found == Profiles.end() ? 0: int(found-Profiles.begin());
    }
    QString profileName(Chip8Profile p) {
        return QString::fromLatin1(ProfileNames[profileIndex(p)]);
    }
    bool supportedRom(const QFileInfo& info) {
        const auto ext = info.suffix().toLower();
        return info.isFile() && (ext == "ch8" || ext == "c8" || ext == "sc8" || ext == "xo8" || ext == "rom" || ext == "chip8" || ext == "schip" || ext == "xo");
    }
    QString sizeText(qint64 n) {
        return n<1024 ? QString::number(n)+" B" : QString::number(double(n)/1024, 'f', 1)+" KiB";
    }
    QLabel* secondary(const QString& text, QWidget* parent = nullptr) {
        auto* l = new QLabel(text, parent);
        auto p = l->palette();
        p.setColor(QPalette::WindowText, QColor("#9da7b2"));
        l->setPalette(p);
        return l;
    }
    enum class Glyph {
        Open, Play, Pause, Reset, Library, Display, Save, Load, Debug, Fullscreen, Search
    };
    QIcon icon(Glyph glyph) {
        QPixmap pm(48, 48);
        pm.setDevicePixelRatio(2);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor ink = QApplication::palette().color(QPalette::WindowText);
        p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath path;
        switch (glyph) {
            case Glyph::Open: path.moveTo(3, 19);
            path.lineTo(3, 6);
            path.lineTo(9, 6);
            path.lineTo(11, 8.5);
            path.lineTo(20, 8.5);
            path.lineTo(20, 11);
            path.moveTo(3, 19);
            path.lineTo(6, 11);
            path.lineTo(22, 11);
            path.lineTo(19, 19);
            path.closeSubpath();
            p.drawPath(path);
            break;
            case Glyph::Play: p.setBrush(ink);
            path.moveTo(8, 6);
            path.lineTo(19, 12);
            path.lineTo(8, 18);
            path.closeSubpath();
            p.drawPath(path);
            break;
            case Glyph::Pause: p.setBrush(ink);
            p.drawRoundedRect(QRectF(7, 5.5, 3, 13), .6, .6);
            p.drawRoundedRect(QRectF(14, 5.5, 3, 13), .6, .6);
            break;
            case Glyph::Reset: p.drawArc(QRectF(5, 5, 14, 14), 35*16, 290*16);
            p.drawLine(QPointF(18.5, 4.5), QPointF(18.5, 8.5));
            p.drawLine(QPointF(18.5, 8.5), QPointF(14.5, 8.5));
            break;
            case Glyph::Library: for (int y: {6, 12, 18}) {
                p.drawEllipse(QPointF(5, y), .85, .85);
                p.drawLine(QPointF(9, y), QPointF(20, y));
            }
            break;
            case Glyph::Display: p.drawRoundedRect(QRectF(3.5, 5, 17, 12), 1, 1);
            p.drawLine(QPointF(8, 20), QPointF(16, 20));
            p.drawLine(QPointF(12, 17), QPointF(12, 20));
            break;
            case Glyph::Save: p.drawRoundedRect(QRectF(4.5, 4.5, 15, 15), 1, 1);
            p.drawRect(QRectF(8, 4.5, 8, 5));
            p.drawRect(QRectF(8, 13, 8, 6.5));
            break;
            case Glyph::Load: p.drawLine(QPointF(12, 4), QPointF(12, 15));
            p.drawLine(QPointF(8, 11), QPointF(12, 15));
            p.drawLine(QPointF(16, 11), QPointF(12, 15));
            path.moveTo(5, 15);
            path.lineTo(5, 19);
            path.lineTo(19, 19);
            path.lineTo(19, 15);
            p.drawPath(path);
            break;
            case Glyph::Debug: p.drawRoundedRect(QRectF(4, 5, 16, 14), 1, 1);
            p.drawLine(QPointF(4, 13.5), QPointF(20, 13.5));
            p.drawLine(QPointF(15, 5), QPointF(15, 13.5));
            p.drawLine(QPointF(7, 16), QPointF(11, 16));
            break;
            case Glyph::Fullscreen: for (int x: {5, 19}) for (int y: {5, 19}) {
                p.drawLine(QPointF(x, y), QPointF(x == 5 ? 9: 15, y));
                p.drawLine(QPointF(x, y), QPointF(x, y == 5 ? 9: 15));
            }
            break;
            case Glyph::Search: p.drawEllipse(QRectF(4.5, 4.5, 11, 11));
            p.drawLine(QPointF(14, 14), QPointF(20, 20));
            break;
        }
        p.end();
        QIcon result(pm);
        QPixmap disabled(48, 48);
        disabled.setDevicePixelRatio(2);
        disabled.fill(Qt::transparent);
        QPainter muted(&disabled);
        muted.setOpacity(.34);
        muted.drawPixmap(0, 0, pm);
        muted.end();
        result.addPixmap(disabled, QIcon::Disabled);
        return result;
    }
}
class GameDisplay final : public QWidget {
    public:
    explicit GameDisplay(Session& session, QWidget* parent = nullptr): QWidget(parent), session_(session) {
        setObjectName("gameDisplay");
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(tr("CHIP-8 game display"));
        setAttribute(Qt::WA_OpaquePaintEvent);
        connect(&session_, &Session::frameChanged, this, [this] {
            refresh();
        });
        connect(&session_, &Session::romChanged, this, [this] {
            refresh();
        });
    }
    QSize minimumSizeHint() const override {
        return {128, 64};
    }
    void setPaletteIndex(int index) {
        palette_ = std::clamp(index, 0, 3);
        refresh();
    }
    void refresh() {
        const int w = int(session_.chip().display_width()), h = int(session_.chip().display_height());
        auto pixels = session_.chip().framebuffer();
        if (w <= 0 || h <= 0 || pixels.size() != std::size_t(w*h)) {
            frame_ = QImage();
            update();
            return;
        }
        if (frame_.size() != QSize(w, h)) frame_ = QImage(w, h, QImage::Format_RGB32);
        for (int y = 0; y<h; ++y) {
            auto* line = reinterpret_cast<QRgb*>(frame_.scanLine(y));
            for (int x = 0; x<w; ++x) line[x] = Palettes[palette_][pixels[std::size_t(y*w+x)]&3u];
        }
        update();
    }
    protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor("#15181c"));
        if (!session_.hasRom() || frame_.isNull()) {
            p.setPen(QColor("#9da7b2"));
            p.drawText(rect(), Qt::AlignCenter, tr("Open a ROM to begin"));
            return;
        }
        const qreal dpr = devicePixelRatioF(), w = width()*dpr, h = height()*dpr;
        qreal s = std::min(w/frame_.width(), h/frame_.height());
        if (s >= 1) s = std::floor(s);
        const qreal tw = frame_.width()*s, th = frame_.height()*s;
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(QRectF(std::floor((w-tw)/2)/dpr, std::floor((h-th)/2)/dpr, tw/dpr, th/dpr), frame_);
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier)) {
            QWidget::keyPressEvent(e);
            return;
        }
        if (e->key() == Qt::Key_Space) {
            if (!e->isAutoRepeat()) session_.togglePause();
            e->accept();
            return;
        }
        auto i = std::find(KeyMap.begin(), KeyMap.end(), e->key());
        if (i != KeyMap.end()) {
            if (!e->isAutoRepeat()) session_.setKey(unsigned(i-KeyMap.begin()), true);
            e->accept();
            return;
        }
        QWidget::keyPressEvent(e);
    }
    void keyReleaseEvent(QKeyEvent* e) override {
        auto i = std::find(KeyMap.begin(), KeyMap.end(), e->key());
        if (i != KeyMap.end()) {
            if (!e->isAutoRepeat()) session_.setKey(unsigned(i-KeyMap.begin()), false);
            e->accept();
            return;
        }
        QWidget::keyReleaseEvent(e);
    }
    void focusOutEvent(QFocusEvent* e) override {
        session_.clearInput();
        QWidget::focusOutEvent(e);
    }
    private:
    Session& session_;
    int palette_ = 0;
    QImage frame_;
};
void applyDesktopAppearance() {
    QApplication::setStyle("Fusion");
    QPalette pal;
    pal.setColor(QPalette::Window, QColor("#25282d"));
    pal.setColor(QPalette::WindowText, QColor("#e2e6eb"));
    pal.setColor(QPalette::Base, QColor("#1f2227"));
    pal.setColor(QPalette::AlternateBase, QColor("#24282d"));
    pal.setColor(QPalette::Text, QColor("#e2e6eb"));
    pal.setColor(QPalette::Button, QColor("#2c3036"));
    pal.setColor(QPalette::ButtonText, QColor("#e2e6eb"));
    pal.setColor(QPalette::Light, QColor("#3b4149"));
    pal.setColor(QPalette::Mid, QColor("#565e68"));
    pal.setColor(QPalette::Dark, QColor("#17191d"));
    pal.setColor(QPalette::Highlight, QColor("#395975"));
    pal.setColor(QPalette::HighlightedText, Qt::white);
    pal.setColor(QPalette::Link, QColor("#92bbe3"));
    pal.setColor(QPalette::ToolTipBase, QColor("#30343b"));
    pal.setColor(QPalette::ToolTipText, QColor("#eef1f5"));
    pal.setColor(QPalette::PlaceholderText, QColor("#8793a0"));
    for (auto role: {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) pal.setColor(QPalette::Disabled, role, QColor("#69737e"));
    QApplication::setPalette(pal);
    auto font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    if (font.pointSize()<10) font.setPointSize(10);
    QApplication::setFont(font);
    qApp->setStyleSheet(R"qss(
QMainWindow::separator { background:#393e45;width:5px;height:5px;}
QMenuBar { background:#25282d;border-bottom:1px solid #393e45;padding:2px 5px;}
QMenuBar::item { padding:6px 9px;}
QMenuBar::item:selected { background:#353a42;}
QMenu { border:1px solid #41464f;padding:4px;}
QMenu::item { padding:6px 28px 6px 24px;}
QToolBar { background:#25282d;border-bottom:1px solid #393e45;spacing:4px;padding:4px;}
QToolBar::separator { background:#444950;width:1px;margin:4px;}
QToolButton { border:1px solid transparent;border-radius:3px;padding:5px;}
QToolButton:hover { background:#333940;}
QToolButton:checked { background:#3a4e61;border-color:#516981;}
QPushButton { background:#30343a;border:1px solid #474d55;border-radius:4px;padding:6px 11px;}
QPushButton:hover { background:#3b424b;}
QPushButton:disabled { background:#25282d;color:#69737e;}
QLineEdit { border:1px solid #424851;background:#1f2227;border-radius:4px;padding:6px 8px;}
QLineEdit:focus { border-color:#7194b7;}
QTreeWidget { border:1px solid #383d44;}
QHeaderView::section { background:#292d33;border:none;border-right:1px solid #373c43;border-bottom:1px solid #3c4148;padding:7px 8px;color:#b6c0cb;}
QTableView QHeaderView::section { padding:3px 2px;}
QTreeWidget::item { padding:5px 3px;}
QTabBar::tab { padding:7px 13px;color:#a6b0bb;border-bottom:2px solid transparent;}
QTabBar::tab:selected { color:#f0f3f5;border-bottom-color:#82a8ca;}
QDockWidget::title { background:#2b2f35;padding:4px 8px;border-bottom:1px solid #41464f;}
QStatusBar { background:#22252a;border-top:1px solid #393e45;padding:1px 7px;}
QStatusBar::item { border:none;}
QStatusBar QLabel { padding:0 4px;}

)qss");
}
MainWindow::MainWindow(Session& session, bool persistent): session_(session), persistent_(persistent) {
    setObjectName("mainWindow");
    setWindowTitle(tr("CHIP-8"));
    setAcceptDrops(true);
    setMinimumSize(590, 400);
    resize(1060, 680);
    pages_ = new QStackedWidget(this);
    pages_->setMinimumSize(128, 64);
    pages_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    setCentralWidget(pages_);
    game_ = new GameDisplay(session_, pages_);
    pages_->addWidget(game_);
    createLibrary();
    createActions();
    createStatusBar();
    debuggerDock_ = new QDockWidget(tr("Debugger"), this);
    debuggerDock_->setObjectName("debuggerDock");
    debuggerDock_->setAllowedAreas(Qt::AllDockWidgetAreas);
    debugger_ = new Debugger(session_, debuggerDock_);
    debuggerDock_->setWidget(debugger_);
    addDockWidget(Qt::BottomDockWidgetArea, debuggerDock_);
    debuggerDock_->hide();
    connect(debuggerDock_, &QDockWidget::visibilityChanged, this, [this](bool v) {
        QSignalBlocker b(debugAction_);
        debugAction_->setChecked(v);
        if (v) {
            setMinimumSize(debuggerDock_->isFloating() ? QSize(590, 400) : QSize(680, 600));
            debugger_->refresh();
        } else setMinimumSize(590, 400);
    });
    connect(debuggerDock_, &QDockWidget::topLevelChanged, this, [this](bool floating) {
        setMinimumSize(!floating && debuggerDock_->isVisible() ? QSize(680, 600) : QSize(590, 400));
    });
    connect(&session_, &Session::changed, this, [this] {
        updateActions();
    });
    connect(&session_, &Session::message, this, [this](const QString& m) {
        statusBar()->showMessage(m, 8000);
    });
    connect(&session_, &Session::romChanged, this, [this](const QString& path) {
        if (!path.isEmpty()) {
            setWindowTitle(QFileInfo(path).fileName()+tr(" — CHIP-8"));
            addRecent(path);
        }
        updateActions();
    });
    restorePreferences();
    setDisplayPalette(palette_);
    showLibrary();
    updateActions();
}
void MainWindow::createActions() {
    auto make = [this](QString title, QIcon ic, QKeySequence key, auto callback) {
        auto* a = new QAction(ic, title, this);
        if (!key.isEmpty()) a->setShortcut(key);
        connect(a, &QAction::triggered, this, callback);
        return a;
    };
    auto* open = make(tr("&Open ROM…"), icon(Glyph::Open), QKeySequence::Open, [this] {
        chooseRom();
    });
    open->setObjectName("openRomAction");
    auto* folder = make(tr("Open ROM &folder…"), {}, QKeySequence("Ctrl+Shift+O"), [this] {
        chooseDirectory();
    });
    libraryAction_ = make(tr("&Library"), icon(Glyph::Library), QKeySequence("Ctrl+L"), [this] {
        showLibrary();
    });
    libraryAction_->setObjectName("libraryAction");
    playAction_ = make(tr("&Display"), icon(Glyph::Display), {}, [this] {
        showGame();
    });
    pauseAction_ = make(tr("&Pause"), icon(Glyph::Pause), QKeySequence(Qt::Key_Pause), [this] {
        session_.togglePause();
    });
    pauseAction_->setObjectName("pauseAction");
    resetAction_ = make(tr("&Reset ROM"), icon(Glyph::Reset), {}, [this] {
        session_.reset();
    });
    saveAction_ = make(tr("&Save state"), icon(Glyph::Save), QKeySequence(Qt::Key_F5), [this] {
        session_.saveState();
    });
    loadAction_ = make(tr("&Load state"), icon(Glyph::Load), QKeySequence(Qt::Key_F8), [this] {
        session_.loadState();
    });
    rewindAction_ = make(tr("Re&wind"), {}, QKeySequence(Qt::Key_F7), [this] {
        session_.rewind();
    });
    stepAction_ = make(tr("Step instruction"), {}, QKeySequence("Ctrl+N"), [this] {
        session_.step();
    });
    tickAction_ = make(tr("Advance timer"), {}, QKeySequence("Ctrl+T"), [this] {
        session_.tick();
    });
    debugAction_ = make(tr("&Debugger"), icon(Glyph::Debug), QKeySequence(Qt::Key_F9), [this](bool checked) {
        showDebugger(checked);
    });
    debugAction_->setCheckable(true);
    debugAction_->setObjectName("debugAction");
    fullscreenAction_ = make(tr("&Fullscreen"), icon(Glyph::Fullscreen), QKeySequence(Qt::Key_F11), [this](bool checked) {
        setFullscreen(checked);
    });
    fullscreenAction_->setCheckable(true);
    muteAction_ = make(tr("&Mute audio"), {}, QKeySequence("Ctrl+M"), [this](bool checked) {
        session_.setMuted(checked);
    });
    muteAction_->setCheckable(true);
    auto* settings = make(tr("&Preferences…"), {}, QKeySequence("Ctrl+,"), [this] {
        editSettings();
    });
    auto* controls = make(tr("&Controls"), {}, QKeySequence(Qt::Key_F10), [this] {
        showControls();
    });
    auto* quit = make(tr("&Quit"), {}, QKeySequence::Quit, [this] {
        close();
    });
    auto* profile = make(tr("Next compatibility profile"), {}, QKeySequence(Qt::Key_F6), [this] {
        cycleProfile();
    });
    auto* faster = make(tr("Increase speed"), {}, QKeySequence("Ctrl+PageUp"), [this] {
        session_.setSpeed(session_.speed()+50);
    });
    auto* slower = make(tr("Decrease speed"), {}, QKeySequence("Ctrl+PageDown"), [this] {
        session_.setSpeed(session_.speed()-50);
    });
    auto* breakpoint = make(tr("Edit breakpoint…"), {}, QKeySequence(Qt::Key_F12), [this] {
        showDebugger(true);
        debugger_->editBreakpoint();
    });
    auto* file = menuBar()->addMenu(tr("&File"));
    file->addAction(open);
    file->addAction(folder);
    file->addAction(libraryAction_);
    file->addSeparator();
    file->addAction(saveAction_);
    file->addAction(loadAction_);
    file->addSeparator();
    file->addAction(quit);
    auto* emu = menuBar()->addMenu(tr("&Emulation"));
    for (auto* a: {pauseAction_, resetAction_, rewindAction_}) emu->addAction(a);
    emu->addSeparator();
    for (auto* a: {profile, faster, slower, muteAction_}) emu->addAction(a);
    auto* view = menuBar()->addMenu(tr("&View"));
    for (auto* a: {libraryAction_, playAction_, fullscreenAction_}) view->addAction(a);
    view->addSeparator();
    auto* palettes = view->addMenu(tr("Display palette"));
    auto* group = new QActionGroup(this);
    group->setExclusive(true);
    group->setObjectName("paletteGroup");
    for (int i = 0; i<int(PaletteNames.size()); ++i) {
        auto* a = palettes->addAction(QString::fromLatin1(PaletteNames[i]));
        a->setData(i);
        a->setCheckable(true);
        a->setShortcut(QKeySequence(Qt::Key_F1+i));
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            setDisplayPalette(i);
        });
    }
    auto* tools = menuBar()->addMenu(tr("&Tools"));
    for (auto* a: {debugAction_, stepAction_, tickAction_, breakpoint}) tools->addAction(a);
    tools->addSeparator();
    tools->addAction(settings);
    menuBar()->addMenu(tr("&Help"))->addAction(controls);
    toolbar_ = addToolBar(tr("Main toolbar"));
    toolbar_->setObjectName("mainToolbar");
    toolbar_->setMovable(false);
    toolbar_->setIconSize(QSize(20, 20));
    toolbar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    for (auto* a: {open, libraryAction_, playAction_}) {
        toolbar_->addAction(a);
    }
    toolbar_->addSeparator();
    toolbar_->addAction(pauseAction_);
    toolbar_->addAction(resetAction_);
    toolbar_->addSeparator();
    toolbar_->addAction(saveAction_);
    toolbar_->addAction(loadAction_);
    auto* spacer = new QWidget(toolbar_);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar_->addWidget(spacer);
    toolbar_->addAction(debugAction_);
    toolbar_->addAction(fullscreenAction_);
    auto bind = [this](int key, auto callback) {
        auto* a = new QAction(game_);
        a->setShortcut(QKeySequence(key));
        a->setShortcutContext(Qt::WidgetShortcut);
        game_->addAction(a);
        connect(a, &QAction::triggered, this, callback);
    };
    bind(Qt::Key_Backspace, [this] {
        session_.reset();
    });
    bind(Qt::Key_N, [this] {
        if (session_.paused()) session_.step();
    });
    bind(Qt::Key_T, [this] {
        if (session_.paused()) session_.tick();
    });
    bind(Qt::Key_M, [this] {
        session_.setMuted(!session_.muted());
    });
    bind(Qt::Key_PageUp, [this] {
        session_.setSpeed(session_.speed()+50);
    });
    bind(Qt::Key_PageDown, [this] {
        session_.setSpeed(session_.speed()-50);
    });
    bind(Qt::Key_Escape, [this] {
        if (isFullScreen()) setFullscreen(false);
        else showLibrary();
    });
}
void MainWindow::createLibrary() {
    library_ = new QWidget(pages_);
    library_->setObjectName("romLibrary");
    auto* layout = new QVBoxLayout(library_);
    layout->setContentsMargins(24, 21, 24, 18);
    layout->setSpacing(12);
    auto* top = new QHBoxLayout;
    auto* heading = new QLabel(tr("ROM library"), library_);
    auto f = heading->font();
    f.setPointSize(16);
    f.setWeight(QFont::DemiBold);
    heading->setFont(f);
    top->addWidget(heading);
    top->addStretch();
    auto* open = new QPushButton(icon(Glyph::Open), tr("Open ROM…"), library_);
    open->setObjectName("libraryOpenButton");
    connect(open, &QPushButton::clicked, this, [this] {
        chooseRom();
    });
    top->addWidget(open);
    layout->addLayout(top);
    auto* tabs = new QHBoxLayout;
    libraryTabs_ = new QTabBar(library_);
    libraryTabs_->setExpanding(false);
    libraryTabs_->setDrawBase(false);
    libraryTabs_->addTab(tr("Folder"));
    libraryTabs_->addTab(tr("Recent"));
    tabs->addWidget(libraryTabs_);
    tabs->addStretch();
    search_ = new QLineEdit(library_);
    search_->setPlaceholderText(tr("Search ROMs"));
    search_->setClearButtonEnabled(true);
    search_->setMaximumWidth(280);
    search_->setAccessibleName(tr("Search ROMs"));
    search_->setObjectName("romSearch");
    search_->addAction(icon(Glyph::Search), QLineEdit::LeadingPosition);
    tabs->addWidget(search_, 1);
    layout->addLayout(tabs);
    auto* location = new QHBoxLayout;
    directoryLabel_ = secondary({}, library_);
    directoryLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    directoryLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    location->addWidget(directoryLabel_, 1);
    auto* browse = new QPushButton(tr("Browse folder…"), library_);
    connect(browse, &QPushButton::clicked, this, [this] {
        chooseDirectory();
    });
    location->addWidget(browse);
    auto* refresh = new QPushButton(tr("Refresh"), library_);
    connect(refresh, &QPushButton::clicked, this, [this] {
        refreshLibrary();
    });
    location->addWidget(refresh);
    layout->addLayout(location);
    romTable_ = new QTreeWidget(library_);
    romTable_->setObjectName("romTable");
    romTable_->setAccessibleName(tr("Available ROMs"));
    romTable_->setHeaderLabels({tr("Name"), tr("Format"), tr("Size"), tr("Modified")});
    romTable_->setRootIsDecorated(false);
    romTable_->setAlternatingRowColors(true);
    romTable_->setUniformRowHeights(true);
    romTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    romTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    romTable_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i<4; ++i) romTable_->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    romTable_->header()->setStretchLastSection(false);
    romTable_->setSortingEnabled(true);
    romTable_->sortItems(0, Qt::AscendingOrder);
    layout->addWidget(romTable_, 1);
    auto* foot = new QHBoxLayout;
    libraryStatus_ = secondary({}, library_);
    foot->addWidget(libraryStatus_, 1);
    auto* launch = new QPushButton(icon(Glyph::Play), tr("Run selected"), library_);
    launch->setObjectName("launchRomButton");
    launch->setEnabled(false);
    connect(launch, &QPushButton::clicked, this, [this] {
        if (auto* item = romTable_->currentItem(); item && !item->isHidden()) openRom(item->data(0, Qt::UserRole).toString());
    });
    foot->addWidget(launch);
    layout->addLayout(foot);
    connect(romTable_, &QTreeWidget::itemSelectionChanged, this, [this, launch] {
        auto* item = romTable_->currentItem();
        launch->setEnabled(item && item->isSelected() && !item->isHidden());
    });
    connect(romTable_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (item && !item->isHidden()) openRom(item->data(0, Qt::UserRole).toString());
    });
    connect(search_, &QLineEdit::textChanged, this, [this] {
        filterLibrary();
    });
    connect(libraryTabs_, &QTabBar::currentChanged, this, [this] {
        refreshLibrary();
    });
    pages_->addWidget(library_);
}
void MainWindow::createStatusBar() {
    stateLabel_ = new QLabel(tr("Ready"), this);
    stateLabel_->setMinimumWidth(65);
    profileLabel_ = secondary({}, this);
    speedLabel_ = secondary({}, this);
    displayLabel_ = secondary({}, this);
    statusBar()->addWidget(stateLabel_);
    for (auto* l: {profileLabel_, speedLabel_, displayLabel_}) statusBar()->addPermanentWidget(l);
}
bool MainWindow::showingLibrary() const {
    return pages_->currentWidget() == library_;
}
void MainWindow::showLibrary() {
    if (debuggerDock_) debuggerDock_->hide();
    session_.setInputSuspended(true);
    pages_->setCurrentWidget(library_);
    refreshLibrary();
    romTable_->setFocus();
    updateActions();
}
void MainWindow::showGame() {
    if (!session_.hasRom()) return;
    pages_->setCurrentWidget(game_);
    session_.setInputSuspended(false);
    game_->refresh();
    game_->setFocus(Qt::OtherFocusReason);
    updateActions();
}
void MainWindow::showDebugger(bool visible) {
    if (visible && session_.hasRom()) showGame();
    debuggerDock_->setVisible(visible);
    if (visible) {
        if (!debuggerDock_->isFloating()) resizeDocks({debuggerDock_}, {std::clamp(height() / 2, 260, std::max(260, height() - 200))}, Qt::Vertical);
        debugger_->refresh();
    }
    QSignalBlocker b(debugAction_);
    debugAction_->setChecked(visible);
}
void MainWindow::setFullscreen(bool full) {
    if (full == isFullScreen()) return;
    if (full) {
        if (!session_.hasRom()) {
            QSignalBlocker b(fullscreenAction_);
            fullscreenAction_->setChecked(false);
            return;
        }
        showGame();
        debuggerBeforeFullscreen_ = debuggerDock_->isVisible();
        debuggerDock_->hide();
        menuBar()->hide();
        toolbar_->hide();
        statusBar()->hide();
        showFullScreen();
    } else {
        showNormal();
        menuBar()->show();
        toolbar_->show();
        statusBar()->show();
        if (debuggerBeforeFullscreen_) debuggerDock_->show();
    }
    QSignalBlocker b(fullscreenAction_);
    fullscreenAction_->setChecked(full);
}
void MainWindow::setDisplayPalette(int i) {
    palette_ = std::clamp(i, 0, 3);
    game_->setPaletteIndex(palette_);
    if (auto* group = findChild<QActionGroup*>("paletteGroup")) for (auto* a: group->actions()) a->setChecked(a->data().toInt() == palette_);
}
void MainWindow::cycleProfile() {
    session_.setProfile(Profiles[(profileIndex(session_.profile())+1)%Profiles.size()]);
}
void MainWindow::setLibraryDirectory(const QString& path) {
    if (!QFileInfo(path).isDir()) return;
    libraryDirectory_ = QDir(path).absolutePath();
    if (libraryTabs_->currentIndex() != 0) libraryTabs_->setCurrentIndex(0);
    refreshLibrary();
}
void MainWindow::refreshLibrary() {
    romTable_->clear();
    const bool recent = libraryTabs_->currentIndex() == 1;
    directoryLabel_->setText(recent ? tr("Recently opened ROMs"): QDir::toNativeSeparators(libraryDirectory_));
    directoryLabel_->setToolTip(directoryLabel_->text());
    QStringList paths;
    bool capped = false;
    if (recent) {
        for (const auto& path: recent_) if (QFileInfo(path).isFile()) paths.append(path);
    } else {
        QDirIterator it(libraryDirectory_, QDir::Files|QDir::Readable|QDir::NoDotAndDotDot);
        unsigned visited = 0;
        while (it.hasNext()) {
            if (visited >= 16384 || paths.size() >= 4096) {
                capped = true;
                break;
            }
            ++visited;
            const QFileInfo info(it.next());
            if (supportedRom(info)) paths.append(info.absoluteFilePath());
        }
    }
    romTable_->setSortingEnabled(false);
    for (const auto& path: paths) {
        const QFileInfo info(path);
        auto* row = new QTreeWidgetItem(romTable_);
        row->setText(0, info.completeBaseName());
        row->setText(1, info.suffix().toUpper());
        row->setText(2, sizeText(info.size()));
        row->setText(3, info.lastModified().toString("yyyy-MM-dd  HH:mm"));
        row->setData(0, Qt::UserRole, info.absoluteFilePath());
        row->setToolTip(0, QDir::toNativeSeparators(info.absoluteFilePath()));
    }
    romTable_->setSortingEnabled(!recent);
    romTable_->setProperty("scanCapped", capped);
    filterLibrary();
}
void MainWindow::filterLibrary() {
    const auto needle = search_->text().trimmed();
    int visible = 0;
    for (int i = 0; i<romTable_->topLevelItemCount(); ++i) {
        auto* row = romTable_->topLevelItem(i);
        const bool match = needle.isEmpty() || row->text(0).contains(needle, Qt::CaseInsensitive) || row->text(1).contains(needle, Qt::CaseInsensitive);
        row->setHidden(!match);
        if (match)++visible;
    }
    if (auto* i = romTable_->currentItem(); i && i->isHidden()) romTable_->clearSelection();
    QString text = visible == 0 ? tr("No matching ROMs"): tr("%1 ROMs").arg(visible);
    if (romTable_->property("scanCapped").toBool()) text += tr(" · directory limit reached");
    libraryStatus_->setText(text);
}
void MainWindow::addRecent(const QString& path) {
    const auto absolute = QFileInfo(path).absoluteFilePath();
    recent_.removeAll(absolute);
    recent_.prepend(absolute);
    while (recent_.size()>20) recent_.removeLast();
    if (persistent_) QSettings().setValue("library/recent", recent_);
}
bool MainWindow::openRom(const QString& path, bool showError) {
    if (!session_.loadRom(path, session_.profile())) {
        if (showError) {
            session_.setInputSuspended(true);
            QMessageBox::warning(this, tr("Could not open ROM"), tr("Unable to load %1. Check the file and compatibility profile.").arg(QFileInfo(path).fileName()));
            session_.setInputSuspended(showingLibrary());
        }
        return false;
    }
    libraryDirectory_ = QFileInfo(path).absolutePath();
    showGame();
    return true;
}
void MainWindow::chooseRom() {
    session_.setInputSuspended(true);
    const auto path = QFileDialog::getOpenFileName(this, tr("Open ROM"), libraryDirectory_, tr("CHIP-8 ROMs (*.ch8 *.c8 *.sc8 *.xo8 *.rom *.chip8 *.schip *.xo);;All files (*)"));
    session_.setInputSuspended(showingLibrary());
    if (!path.isEmpty()) openRom(path);
}
void MainWindow::chooseDirectory() {
    session_.setInputSuspended(true);
    const auto path = QFileDialog::getExistingDirectory(this, tr("Open ROM folder"), libraryDirectory_);
    session_.setInputSuspended(showingLibrary());
    if (!path.isEmpty()) {
        setLibraryDirectory(path);
        showLibrary();
    }
}
void MainWindow::editSettings() {
    session_.setInputSuspended(true);
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Preferences"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    auto* profiles = new QComboBox(&dialog);
    for (auto n: ProfileNames) profiles->addItem(QString::fromLatin1(n));
    profiles->setCurrentIndex(profileIndex(session_.profile()));
    auto* speed = new QSpinBox(&dialog);
    speed->setRange(60, 20000);
    speed->setSingleStep(50);
    speed->setSuffix(tr(" Hz"));
    speed->setValue(session_.speed());
    auto* palettes = new QComboBox(&dialog);
    for (auto n: PaletteNames) palettes->addItem(QString::fromLatin1(n));
    palettes->setCurrentIndex(palette_);
    auto* muted = new QCheckBox(tr("Mute audio"), &dialog);
    muted->setChecked(session_.muted());
    form->addRow(tr("Compatibility"), profiles);
    form->addRow(tr("CPU speed"), speed);
    form->addRow(tr("Display palette"), palettes);
    form->addRow(tr("Audio"), muted);
    layout->addLayout(form);
    auto* hint = secondary(tr("Changing the compatibility profile reloads the current ROM."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.setMinimumWidth(360);
    if (dialog.exec() == QDialog::Accepted) {
        const auto p = Profiles[profiles->currentIndex()];
        if (p != session_.profile()) session_.setProfile(p);
        session_.setSpeed(speed->value());
        setDisplayPalette(palettes->currentIndex());
        session_.setMuted(muted->isChecked());
        savePreferences();
    }
    session_.setInputSuspended(showingLibrary());
}
void MainWindow::showControls() {
    session_.setInputSuspended(true);
    QMessageBox box(QMessageBox::Information, tr("Controls"), tr("CHIP-8 keypad is mapped to the left-side keyboard grid.\n\nCHIP-8    Keyboard\n1 2 3 C   1 2 3 4\n4 5 6 D   Q W E R\n7 8 9 E   A S D F\nA 0 B F   Z X C V\n\nWhile the display is focused:\nSpace: Run / pause\nBackspace: Reset\nN / T: Step instruction / timer\nPage Up / Down: CPU speed\nM: Mute\nEsc: Library / leave fullscreen\n\nF1–F4: Palette   F5: Save   F6: Profile\nF7: Rewind   F8: Load   F9: Debugger\nF11: Fullscreen   F12: Breakpoint\n\nController: D-pad → 2/8/4/6, A/B/X/Y → 5/0/A/B, LB/RB → 1/3, Start → pause."), QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.exec();
    session_.setInputSuspended(showingLibrary());
}
void MainWindow::updateActions() {
    const bool loaded = session_.hasRom(), stopped = session_.chip().stopped(), paused = session_.paused(), library = showingLibrary();
    playAction_->setEnabled(loaded && library);
    libraryAction_->setEnabled(!library);
    pauseAction_->setEnabled(loaded && !library && !stopped);
    const auto pauseText = paused ? tr("&Resume"): tr("&Pause");
    if (pauseAction_->text() != pauseText) {
        pauseAction_->setText(pauseText);
        pauseAction_->setIcon(icon(paused ? Glyph::Play: Glyph::Pause));
    }
    resetAction_->setEnabled(loaded);
    saveAction_->setEnabled(loaded);
    loadAction_->setEnabled(loaded);
    rewindAction_->setEnabled(loaded && session_.historySize()>0);
    stepAction_->setEnabled(loaded && !stopped && paused && !library);
    tickAction_->setEnabled(loaded && !stopped && paused && !library);
    fullscreenAction_->setEnabled(loaded);
    {
        QSignalBlocker b(muteAction_);
        muteAction_->setChecked(session_.muted());
    }
    stateLabel_->setText(!loaded ? tr("Ready"): stopped ? (session_.chip().fault().empty() ? tr("Stopped"): tr("Fault")): library ? tr("Library"): paused ? tr("Paused"): tr("Running"));
    profileLabel_->setText(profileName(session_.profile()));
    speedLabel_->setText(QString::number(session_.speed())+tr(" Hz"));
    displayLabel_->setText(QString("%1 × %2").arg(session_.chip().display_width()).arg(session_.chip().display_height()));
}
void MainWindow::restorePreferences() {
    const auto roms = QDir::current().filePath("roms");
    libraryDirectory_ = QFileInfo(roms).isDir() ? roms: QDir::homePath();
    if (!persistent_) return;
    QSettings s;
    const auto saved = s.value("library/directory").toString();
    if (QFileInfo(saved).isDir()) libraryDirectory_ = saved;
    recent_ = s.value("library/recent").toStringList().mid(0, 20);
    palette_ = std::clamp(s.value("display/palette", 0).toInt(), 0, 3);
    session_.setProfile(Profiles[std::clamp(s.value("emulation/profile", 0).toInt(), 0, 3)]);
    session_.setSpeed(s.value("emulation/speed", 700).toInt());
    session_.setMuted(s.value("audio/muted", false).toBool());
    const auto g = s.value("window/geometry").toByteArray();
    if (!g.isEmpty()) restoreGeometry(g);
    const auto state = s.value("window/state").toByteArray();
    if (!state.isEmpty()) restoreState(state);
}
void MainWindow::savePreferences() const {
    if (!persistent_) return;
    QSettings s;
    s.setValue("library/directory", libraryDirectory_);
    s.setValue("library/recent", recent_);
    s.setValue("display/palette", palette_);
    s.setValue("emulation/profile", profileIndex(session_.profile()));
    s.setValue("emulation/speed", session_.speed());
    s.setValue("audio/muted", session_.muted());
    if (!isFullScreen()) {
        s.setValue("window/geometry", saveGeometry());
        s.setValue("window/state", saveState());
    }
}
void MainWindow::closeEvent(QCloseEvent* e) {
    session_.clearInput();
    savePreferences();
    QMainWindow::closeEvent(e);
}
void MainWindow::changeEvent(QEvent* e) {
    if (e->type() == QEvent::ActivationChange && !isActiveWindow()) {
        session_.clearInput();
    }
    QMainWindow::changeEvent(e);
}
void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    const auto urls = e->mimeData()->urls();
    if (urls.size() == 1 && urls.front().isLocalFile() && QFileInfo(urls.front().toLocalFile()).isFile()) e->acceptProposedAction();
}
void MainWindow::dropEvent(QDropEvent* e) {
    const auto urls = e->mimeData()->urls();
    if (urls.size() == 1 && urls.front().isLocalFile() && openRom(urls.front().toLocalFile())) e->acceptProposedAction();
}
bool MainWindow::runSmoke(const QString& rom, const QString& screenshotDirectory) {
    auto capture = [&](QString name) {
        qApp->processEvents();
        if (screenshotDirectory.isEmpty()) return true;
        QDir dir(screenshotDirectory);
        if (!dir.exists() && !QDir().mkpath(screenshotDirectory)) return false;
        auto pic = grab();
        return !pic.isNull() && pic.save(dir.filePath(name));
    };
    resize(1160, 780);
    show();
    showLibrary();
    if (!rom.isEmpty()) setLibraryDirectory(QFileInfo(rom).absolutePath());
    qApp->processEvents();
    if (!showingLibrary() || !capture("library.png")) return false;
    QTemporaryDir fixture;
    if (!fixture.isValid()) return false;
    QString path = fixture.filePath("smoke.ch8");
    if (rom.isEmpty()) {
        QFile f(path);
        const char bytes[] = {char(0x60), char(0x00), char(0x61), char(0x00), char(0xa0), char(0x50), char(0xd0), char(0x15), char(0x12), char(0x08)};
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes, sizeof(bytes)) != qint64(sizeof(bytes))) return false;
    } else {
        path = fixture.filePath(QFileInfo(rom).fileName());
        if (!QFile::copy(rom, path)) return false;
    }
    if (!openRom(path, false) || !session_.hasRom() || showingLibrary()) {
        return false;
    }
    session_.setPaused(false);
    session_.advanceForTest(.08);
    qApp->processEvents();
    if (!capture("game.png")) return false;
    if (rom.isEmpty() || QFileInfo(rom).fileName() == "test.ch8") {
        auto fb = session_.chip().framebuffer();
        if (std::none_of(fb.begin(), fb.end(), [](auto pixel) {
            return pixel != 0;
        })) return false;
    }
    session_.setPaused(true);
    const auto history = session_.historySize();
    if (!session_.chip().stopped()) {
        session_.step();
        if (session_.historySize() <= history && history<180) return false;
        session_.rewind();
    }
    const int selected = palette_;
    setDisplayPalette((palette_+1)%4);
    if (palette_ == selected) return false;
    setDisplayPalette(selected);
    QKeyEvent press(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier);
    QCoreApplication::sendEvent(game_, &press);
    if (!session_.keyPressed(0)) return false;
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_X, Qt::NoModifier);
    QCoreApplication::sendEvent(game_, &release);
    if (session_.keyPressed(0)) return false;
    if (session_.chip().debug_state().memory.empty()) return false;
    showDebugger(true);
    resize(1200, 860);
    if (!debuggerDock_->isVisible() || !capture("debugger.png")) return false;
    showDebugger(false);
    resize(700, 440);
    if (!capture("compact.png")) return false;
    showLibrary();
    libraryTabs_->setCurrentIndex(1);
    if (!showingLibrary() || romTable_->topLevelItemCount() == 0) return false;
    search_->setText("not-a-matching-filename");
    for (int i = 0; i<romTable_->topLevelItemCount(); ++i) if (!romTable_->topLevelItem(i)->isHidden()) return false;
    search_->clear();
    return true;
}
