#pragma once

#include "Session.hpp"
#include <QMainWindow>
#include <QStringList>

class QAction;
class QDockWidget;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTabBar;
class QToolBar;
class QTreeWidget;
class QDragEnterEvent;
class QDropEvent;
class QCloseEvent;
class QEvent;
class Debugger;
class GameDisplay;

void applyDesktopAppearance();

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(Session& session, bool persistent = true);
    bool openRom(const QString& path, bool showError = true);
    void showLibrary();
    void showGame();
    void showDebugger(bool visible);
    void setDisplayPalette(int index);
    void setFullscreen(bool fullscreen);
    void setLibraryDirectory(const QString& path);
    bool runSmoke(const QString& rom, const QString& screenshotDirectory);

protected:
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    Session& session_;
    bool persistent_;
    int palette_ = 0;
    bool debuggerBeforeFullscreen_ = false;
    QString libraryDirectory_;
    QStringList recent_;

    QStackedWidget* pages_ = nullptr;
    QWidget* library_ = nullptr;
    GameDisplay* game_ = nullptr;
    Debugger* debugger_ = nullptr;
    QDockWidget* debuggerDock_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    QTabBar* libraryTabs_ = nullptr;
    QLineEdit* search_ = nullptr;
    QTreeWidget* romTable_ = nullptr;
    QLabel* directoryLabel_ = nullptr;
    QLabel* libraryStatus_ = nullptr;
    QLabel* stateLabel_ = nullptr;
    QLabel* profileLabel_ = nullptr;
    QLabel* speedLabel_ = nullptr;
    QLabel* displayLabel_ = nullptr;

    QAction* libraryAction_ = nullptr;
    QAction* playAction_ = nullptr;
    QAction* pauseAction_ = nullptr;
    QAction* resetAction_ = nullptr;
    QAction* saveAction_ = nullptr;
    QAction* loadAction_ = nullptr;
    QAction* rewindAction_ = nullptr;
    QAction* stepAction_ = nullptr;
    QAction* tickAction_ = nullptr;
    QAction* debugAction_ = nullptr;
    QAction* fullscreenAction_ = nullptr;
    QAction* muteAction_ = nullptr;

    void createActions();
    void createLibrary();
    void createStatusBar();
    void refreshLibrary();
    void filterLibrary();
    void addRecent(const QString& path);
    void chooseRom();
    void chooseDirectory();
    void editSettings();
    void showControls();
    void cycleProfile();
    void updateActions();
    void restorePreferences();
    void savePreferences() const;
    [[nodiscard]] bool showingLibrary() const;
};
