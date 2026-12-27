#pragma once

#include <QWidget>
#include <memory>

class Session;
class QShowEvent;
class QResizeEvent;

class Debugger final : public QWidget {
public:
    explicit Debugger(Session& session, QWidget* parent = nullptr);
    ~Debugger() override;

    void refresh();
    void editBreakpoint();

protected:
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct Ui;
    std::unique_ptr<Ui> ui_;
    Session& session_;
    void scheduleRefresh();
    void arrange();
};
