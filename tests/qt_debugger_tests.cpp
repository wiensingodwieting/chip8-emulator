#include "Debugger.hpp"
#include "Session.hpp"

#include <QAbstractItemModel>
#include <QApplication>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>

#include <iostream>

namespace {
bool check(bool condition, const char* text) {
    if (!condition) std::cerr << "FAIL: " << text << '\n';
    return condition;
}

int rowAt(QAbstractItemModel* model, const QString& address) {
    for (int i = 0; i < model->rowCount(); ++i)
        if (model->index(i, 1).data().toString() == address) return i;
    return -1;
}

QString writeRom(const QTemporaryDir& directory, const QString& name, const QByteArray& data) {
    const auto path = directory.filePath(name);
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() ? path : QString();
}
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir directory;
    if (!directory.isValid()) return 1;
    Session session(nullptr, false, false);
    Debugger debugger(session);
    debugger.resize(1000, 620);
    debugger.show();
    app.processEvents();

    auto* code = debugger.findChild<QTableView*>(QStringLiteral("debugDisassembly"));
    auto* registers = debugger.findChild<QTableWidget*>(QStringLiteral("debugRegisters"));
    auto* memory = debugger.findChild<QTableView*>(QStringLiteral("debugHexMemory"));
    auto* address = debugger.findChild<QLineEdit*>(QStringLiteral("debugMemoryAddress"));
    auto* stack = debugger.findChild<QTableWidget*>(QStringLiteral("debugStack"));
    auto* tabs = debugger.findChild<QTabWidget*>(QStringLiteral("debugDataTabs"));
    auto* status = debugger.findChild<QLabel*>(QStringLiteral("debugStatus"));
    auto* fault = debugger.findChild<QLabel*>(QStringLiteral("debugFault"));
    if (!check(code && registers && memory && address && stack && tabs && status && fault,
               "debugger controls exist")) return 1;
    bool ok = check(code->model()->rowCount() == 0 && memory->model()->rowCount() == 0,
                    "unloaded debugger does not invent data");
    ok &= check(status->text() == QStringLiteral("No ROM"), "unloaded status");

    const auto path = writeRom(directory, QStringLiteral("xo.ch8"),
                               QByteArray::fromHex("f000abcd6007220a120800ee"));
    if (path.isEmpty() || !session.loadRom(path, Chip8Profile::XoChip)) return 1;
    session.setPaused(true);
    debugger.refresh();
    auto* codeModel = code->model();
    const auto initial = rowAt(codeModel, QStringLiteral("0200"));
    ok &= check(initial >= 0, "current instruction visible");
    if (initial < 0) return 1;
    ok &= check(codeModel->index(initial, 2).data().toString() == QStringLiteral("F000 ABCD") &&
                codeModel->index(initial, 3).data().toString() == QStringLiteral("LD") &&
                codeModel->index(initial, 4).data().toString() == QStringLiteral("I, $ABCD"),
                "XO long instruction has correct opcode and operand");
    ok &= check(codeModel->index(initial + 1, 1).data().toString() == QStringLiteral("0204"),
                "XO long instruction advances four bytes");

    auto gutter = codeModel->index(initial, 0);
    QMetaObject::invokeMethod(code, "clicked", Qt::DirectConnection, Q_ARG(QModelIndex, gutter));
    ok &= check(session.breakpoint() == 0x200 && gutter.data().toString() == QStringLiteral("●"),
                "clicking disassembly gutter sets breakpoint");
    QMetaObject::invokeMethod(code, "clicked", Qt::DirectConnection, Q_ARG(QModelIndex, gutter));
    ok &= check(!session.breakpoint(), "clicking same gutter clears breakpoint");

    session.step();
    debugger.refresh();
    const auto next = rowAt(codeModel, QStringLiteral("0204"));
    ok &= check(next >= 0 && codeModel->index(next, 0).data().toString() == QStringLiteral("›"),
                "disassembly current marker follows PC");
    session.step();
    debugger.refresh();
    ok &= check(registers->item(0, 1)->text() == QStringLiteral("07"),
                "register table follows changed V0");
    const int memoryColumns = memory->model()->columnCount() - 2;
    ok &= check(memoryColumns > 0 && memory->model()->rowCount() * memoryColumns == 65536,
                "XO 64KiB memory represented without truncation");
    address->setText(QStringLiteral("FFFF"));
    QMetaObject::invokeMethod(address, "returnPressed", Qt::DirectConnection);
    ok &= check(memory->currentIndex().row() == (65535 / memoryColumns) &&
                memory->currentIndex().column() == (65535 % memoryColumns) + 1,
                "hex navigation reaches last address");
    session.step();
    tabs->setCurrentIndex(1);
    debugger.refresh();
    ok &= check(stack->rowCount() == 1 && stack->item(0, 1)->text() == QStringLiteral("0208") &&
                stack->item(0, 2)->text() == QStringLiteral("Top"),
                "subroutine return address appears in stack");
    session.rewind();
    debugger.refresh();
    ok &= check(stack->rowCount() == 0, "stack follows rewind");

    const auto bad = writeRom(directory, QStringLiteral("fault.ch8"), QByteArray::fromHex("ffff"));
    if (bad.isEmpty() || !session.loadRom(bad, Chip8Profile::Modern)) return 1;
    session.step();
    debugger.refresh();
    ok &= check(status->text() == QStringLiteral("Fault") && fault->isVisible() &&
                !fault->text().isEmpty(), "invalid opcode exposes actual fault");
    tabs->setCurrentIndex(0);
    debugger.refresh();
    ok &= check(memory->model()->rowCount() * (memory->model()->columnCount() - 2) == 4096,
                "memory model updates on profile change");
    auto* compact = debugger.findChild<QTabWidget*>(QStringLiteral("debugCompactTabs"));
    if (!compact) return 1;
    debugger.resize(420, 260);
    app.processEvents();
    ok &= check(compact->isVisible() && compact->count() == 3, "narrow debugger uses full-width tabs");
    compact->setCurrentIndex(1);
    app.processEvents();
    ok &= check(registers->isVisible() && registers->rowCount() == 4,
                "narrow CPU tab exposes all sixteen registers in four rows");
    compact->setCurrentIndex(2);
    app.processEvents();
    debugger.refresh();
    ok &= check(memory->isVisible() && memory->model()->columnCount() == 10,
                "narrow memory tab uses eight byte columns");
    debugger.resize(1080, 370);
    app.processEvents();
    debugger.refresh();
    ok &= check(!compact->isVisible() && code->isVisible() && registers->isVisible() &&
                memory->isVisible(), "short wide dock exposes all three views");
    debugger.resize(1000, 620);
    app.processEvents();
    debugger.refresh();
    ok &= check(!compact->isVisible() && code->isVisible() && registers->isVisible() &&
                memory->isVisible(), "tall wide view retains all panels");

    if (ok) std::cout << "Debugger widget tests passed\n";
    return ok ? 0 : 1;
}
