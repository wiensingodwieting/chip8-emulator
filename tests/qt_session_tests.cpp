#include "Session.hpp"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class SessionTests final : public QObject {
    Q_OBJECT

    static QString rom(const QTemporaryDir& dir, const QString& name,
                       std::initializer_list<unsigned> bytes) {
        auto path = dir.filePath(name);
        QFile file(path);
        QByteArray data;
        for (auto byte : bytes) data.append(static_cast<char>(byte));
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) return {};
        return path;
    }

private slots:
    void transactionalLoad() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Session session(nullptr, false, false);
        const auto path = rom(dir, QStringLiteral("проверка.ch8"), {0x60,1,0x12,2});
        QVERIFY(session.loadRom(path));
        session.step();
        const auto pc = session.chip().debug_state().program_counter;
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(1));
        QVERIFY(!session.loadRom(dir.filePath("missing"), Chip8Profile::XoChip));
        QCOMPARE(session.romPath(), path);
        QCOMPARE(session.chip().debug_state().program_counter, pc);
        QCOMPARE(session.profile(), Chip8Profile::Modern);
        QVERIFY(session.reset());
        QCOMPARE(session.chip().debug_state().program_counter, uint32_t(0x200));
        QVERIFY(session.setProfile(Chip8Profile::XoChip));
        QCOMPARE(session.chip().debug_state().memory.size(), size_t(65536));
    }

    void timers() {
        QTemporaryDir dir;
        Session session(nullptr, false, false);
        QVERIFY(session.loadRom(rom(dir, "timer.ch8", {0x60,0xFF,0xF0,0x15,0xF0,0x18,0x12,6})));
        session.step();
        session.step();
        session.step();
        QCOMPARE(session.chip().debug_state().delay_timer, uint8_t(255));
        session.advanceForTest(10);
        QCOMPARE(session.chip().debug_state().delay_timer, uint8_t(255));
        session.tick();
        session.setPaused(false);
        session.advanceForTest(.051);
        QCOMPARE(session.chip().debug_state().delay_timer, uint8_t(251));
        session.advanceForTest(100);
        QCOMPARE(session.chip().debug_state().delay_timer, uint8_t(245));
        session.setInputSuspended(true);
        session.advanceForTest(.1);
        QCOMPARE(session.chip().debug_state().delay_timer, uint8_t(245));
        session.setInputSuspended(false);
        QVERIFY(session.running());
        session.setSpeed(-10);
        QCOMPARE(session.speed(), 60);
        session.setSpeed(300000);
        QCOMPARE(session.speed(), 20000);
    }

    void mergedInput() {
        QTemporaryDir dir;
        Session session(nullptr, false, false);
        QVERIFY(session.loadRom(rom(dir, "wait.ch8", {0xF0,0x0A,0x12,2})));
        session.step();
        session.setKey(5, true);
        session.setControllerKey(5, true);
        session.setKey(5, false);
        QVERIFY(session.keyPressed(5));
        QCOMPARE(session.chip().debug_state().program_counter, uint32_t(0x200));
        session.setControllerKey(5, false);
        QVERIFY(!session.keyPressed(5));
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(5));
        QCOMPARE(session.chip().debug_state().program_counter, uint32_t(0x202));
        QVERIFY(session.reset());
        session.step();
        session.setKey(6, true);
        session.clearInput();
        session.setKey(6, false);
        QCOMPARE(session.chip().debug_state().program_counter, uint32_t(0x200));
        session.setInputSuspended(true);
        session.setKey(3, true);
        QVERIFY(!session.keyPressed(3));
        session.setInputSuspended(false);
        session.setKey(3, true);
        session.setKey(3, false);
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(3));
    }

    void breakpointRewind() {
        QTemporaryDir dir;
        Session session(nullptr, false, false);
        QVERIFY(session.loadRom(rom(dir, "loop.ch8", {0x70,1,0x12,0})));
        session.setBreakpoint(0x200);
        session.advanceForTest(.01);
        QVERIFY(session.paused());
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(0));
        session.setPaused(false);
        session.advanceForTest(.01);
        QVERIFY(session.paused());
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(1));
        session.setBreakpoint(0xFFFF);
        QCOMPARE(*session.breakpoint(), uint32_t(0x200));
        session.setBreakpoint(std::nullopt);
        session.step();
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(2));
        session.rewind();
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(1));
        session.setPaused(false);
        for (int i = 0; i < 200; ++i) session.advanceForTest(.1);
        QCOMPARE(session.historySize(), size_t(180));
    }

    void savesAndFault() {
        QTemporaryDir dir;
        Session session(nullptr, false, false);
        const auto path = rom(dir, "state.ch8", {0x60,0x12,0x70,1,0x12,2});
        QVERIFY(session.loadRom(path));
        session.step();
        QVERIFY(session.saveState());
        session.step();
        QVERIFY(session.loadState());
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(0x12));
        QCOMPARE(session.historySize(), size_t(0));
        QFile file(path + ".state");
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write("bad"), qint64(3));
        file.close();
        QVERIFY(!session.loadState());
        QCOMPARE(session.chip().debug_state().registers[0], uint8_t(0x12));
        QVERIFY(session.loadRom(rom(dir, "fault.ch8", {0x00,0x01})));
        QSignalSpy signal(&session, &Session::message);
        session.advanceForTest(.01);
        QVERIFY(session.chip().stopped());
        QVERIFY(session.paused());
        QCOMPARE(signal.count(), 1);
        session.advanceForTest(.01);
        QCOMPARE(signal.count(), 1);
    }

    void signalRates() {
        QTemporaryDir dir;
        Session session(nullptr, false, false);
        QSignalSpy frames(&session, &Session::frameChanged);
        QSignalSpy state(&session, &Session::changed);
        QVERIFY(session.loadRom(rom(dir, "draw.ch8", {0x60,0,0x61,0,0xA0,0x50,0xD0,0x15,0x12,6})));
        QCOMPARE(frames.count(), 1);
        frames.clear();
        state.clear();
        for (int i = 0; i < 20; ++i) session.advanceForTest(.008);
        QVERIFY(frames.count() > 0 && frames.count() <= 20);
        QVERIFY(state.count() >= 2 && state.count() <= 4);
    }
};

QTEST_GUILESS_MAIN(SessionTests)
#include "qt_session_tests.moc"
