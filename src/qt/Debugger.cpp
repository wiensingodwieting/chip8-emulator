#include "Debugger.hpp"
#include "Session.hpp"

#include <QAbstractTableModel>
#include <QAction>
#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QFontDatabase>
#include <QFrame>
#include <QEvent>
#include <QPainter>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QFontMetrics>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QShowEvent>
#include <QResizeEvent>
#include <QSplitter>
#include <QStyle>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace {
QString hex(std::uint32_t value, int digits = 4) {
    return QStringLiteral("%1").arg(value, digits, 16, QLatin1Char('0')).toUpper();
}
QString reg(unsigned index) {
    return QStringLiteral("V") + hex(index, 1);
}
QString pair(const QString& a, const QString& b) {
    return a + QStringLiteral(", ") + b;
}
QColor blend(QColor a, QColor b, int factor) {
    const auto mix = [factor](int x, int y) { return (x * (100 - factor) + y * factor) / 100; };
    return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()));
}
QColor syntaxColor() {
    return blend(QApplication::palette().color(QPalette::Text),
                 QApplication::palette().color(QPalette::Highlight), 50);
}
QColor changedColor() {
    const auto base = QApplication::palette().color(QPalette::Base);
    return base.lightness() < 128 ? QColor(233, 191, 112) : QColor(138, 91, 18);
}
QColor breakpointColor() {
    const auto base = QApplication::palette().color(QPalette::Base);
    return base.lightness() < 128 ? QColor(241, 115, 111) : QColor(187, 44, 45);
}
QFont fixedFont() {
    return QFontDatabase::systemFont(QFontDatabase::FixedFont);
}
QString formatByte(std::uint8_t value) {
    return hex(value, 2);
}
std::uint16_t word(std::span<const std::uint8_t> memory, std::size_t address) {
    return static_cast<std::uint16_t>((static_cast<unsigned>(memory[address]) << 8) |
                                      memory[address + 1]);
}
bool hasWord(std::span<const std::uint8_t> memory, std::size_t address) {
    return address < memory.size() && memory.size() - address >= 2;
}

struct Instruction {
    std::uint32_t address{};
    QString bytes;
    QString mnemonic;
    QString operands;
    unsigned size{2};

    bool operator==(const Instruction&) const = default;
};

Instruction decode(std::span<const std::uint8_t> memory, std::uint32_t address,
                   Chip8Profile profile, Quirks quirks) {
    Instruction instruction;
    instruction.address = address;
    if (!hasWord(memory, address)) {
        if (address < memory.size()) {
            instruction.bytes = formatByte(memory[address]);
            instruction.mnemonic = QStringLiteral("DB");
            instruction.operands = QStringLiteral("$") + instruction.bytes;
            instruction.size = 1;
        }
        return instruction;
    }
    const auto opcode = word(memory, address);
    instruction.bytes = hex(opcode);
    const unsigned x = (opcode >> 8) & 0xF;
    const unsigned y = (opcode >> 4) & 0xF;
    const unsigned n = opcode & 0xF, nn = opcode & 0xFF, nnn = opcode & 0xFFF;
    const auto vx = reg(x), vy = reg(y);
    const auto byte = QStringLiteral("$") + hex(nn, 2);
    const auto addr = QStringLiteral("$") + hex(nnn, 3);
    const bool xo = profile == Chip8Profile::XoChip;
    const bool extended = xo || profile == Chip8Profile::SuperChip;
    const auto set = [&](const char* mnemonic, QString operands = {}) {
        instruction.mnemonic = QString::fromLatin1(mnemonic);
        instruction.operands = std::move(operands);
    };
    set("DW", QStringLiteral("$") + hex(opcode));
    switch (opcode & 0xF000) {
    case 0:
        if (opcode == 0x00E0) set("CLS");
        else if (opcode == 0x00EE) set("RET");
        else if (opcode == 0) set("HALT");
        else if (extended && (opcode & 0xFFF0) == 0x00C0) set("SCD", QString::number(n));
        else if (xo && (opcode & 0xFFF0) == 0x00D0) set("SCU", QString::number(n));
        else if (extended && opcode == 0x00FB) set("SCR");
        else if (extended && opcode == 0x00FC) set("SCL");
        else if (extended && opcode == 0x00FD) set("EXIT");
        else if (extended && opcode == 0x00FE) set("LOW");
        else if (extended && opcode == 0x00FF) set("HIGH");
        break;
    case 0x1000: set("JP", addr); break;
    case 0x2000: set("CALL", addr); break;
    case 0x3000: set("SE", pair(vx, byte)); break;
    case 0x4000: set("SNE", pair(vx, byte)); break;
    case 0x5000:
        if (n == 0) set("SE", pair(vx, vy));
        else if (xo && n == 2) set("SAVE", pair(vx, vy));
        else if (xo && n == 3) set("LOAD", pair(vx, vy));
        break;
    case 0x6000: set("LD", pair(vx, byte)); break;
    case 0x7000: set("ADD", pair(vx, byte)); break;
    case 0x8000:
        switch (n) {
        case 0: set("LD", pair(vx, vy)); break;
        case 1: set("OR", pair(vx, vy)); break;
        case 2: set("AND", pair(vx, vy)); break;
        case 3: set("XOR", pair(vx, vy)); break;
        case 4: set("ADD", pair(vx, vy)); break;
        case 5: set("SUB", pair(vx, vy)); break;
        case 6: set("SHR", quirks.shift_uses_vy ? pair(vx, vy) : vx); break;
        case 7: set("SUBN", pair(vx, vy)); break;
        case 0xE: set("SHL", quirks.shift_uses_vy ? pair(vx, vy) : vx); break;
        default: break;
        }
        break;
    case 0x9000: if (n == 0) set("SNE", pair(vx, vy)); break;
    case 0xA000: set("LD", pair(QStringLiteral("I"), addr)); break;
    case 0xB000: set("JP", pair(reg(quirks.jump_uses_vx ? x : 0), addr)); break;
    case 0xC000: set("RND", pair(vx, byte)); break;
    case 0xD000: set("DRW", pair(vx, vy) + QStringLiteral(", ") + QString::number(n)); break;
    case 0xE000:
        if (nn == 0x9E) set("SKP", vx);
        else if (nn == 0xA1) set("SKNP", vx);
        break;
    case 0xF000:
        switch (nn) {
        case 0:
            if (xo && x == 0 && memory.size() - address >= 4) {
                const auto value = hex(word(memory, address + 2));
                instruction.size = 4;
                instruction.bytes += QStringLiteral(" ") + value;
                set("LD", QStringLiteral("I, $") + value);
            }
            break;
        case 0x01: if (xo && x <= 3) set("PLANE", QString::number(x)); break;
        case 0x02: if (xo && x == 0) set("AUDIO"); break;
        case 0x07: set("LD", pair(vx, QStringLiteral("DT"))); break;
        case 0x0A: set("LD", pair(vx, QStringLiteral("K"))); break;
        case 0x15: set("LD", pair(QStringLiteral("DT"), vx)); break;
        case 0x18: set("LD", pair(QStringLiteral("ST"), vx)); break;
        case 0x1E: set("ADD", pair(QStringLiteral("I"), vx)); break;
        case 0x29: set("LD", pair(QStringLiteral("F"), vx)); break;
        case 0x30: if (extended) set("LD", pair(QStringLiteral("HF"), vx)); break;
        case 0x33: set("LD", pair(QStringLiteral("B"), vx)); break;
        case 0x3A: if (xo) set("PITCH", vx); break;
        case 0x55: set("LD", pair(QStringLiteral("[I]"), vx)); break;
        case 0x65: set("LD", pair(vx, QStringLiteral("[I]"))); break;
        case 0x75: if (extended && (xo || x <= 7)) set("LD", pair(QStringLiteral("R"), vx)); break;
        case 0x85: if (extended && (xo || x <= 7)) set("LD", pair(vx, QStringLiteral("R"))); break;
        default: break;
        }
        break;
    default: break;
    }
    return instruction;
}

class CodeModel final : public QAbstractTableModel {
public:
    explicit CodeModel(QObject* parent) : QAbstractTableModel(parent) {}
    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(rows_.size());
    }
    int columnCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : 5;
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (role != Qt::DisplayRole || orientation != Qt::Horizontal) return {};
        static const std::array<QString, 5> headers{QString(), QStringLiteral("Address"),
            QStringLiteral("Opcode"), QStringLiteral("Instruction"), QStringLiteral("Operands")};
        return headers.at(static_cast<std::size_t>(section));
    }
    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) return {};
        const auto& row = rows_[static_cast<std::size_t>(index.row())];
        const auto col = index.column();
        const bool current = row.address == pc_;
        const bool breakpoint = breakpoint_ == row.address;
        if (role == Qt::DisplayRole) {
            switch (col) {
            case 0: return breakpoint ? QStringLiteral("●") : (current ? QStringLiteral("›") : QString());
            case 1: return hex(row.address);
            case 2: return row.bytes;
            case 3: return row.mnemonic;
            case 4: return row.operands;
            default: return {};
            }
        }
        if (role == Qt::TextAlignmentRole && col == 0) return int(Qt::AlignCenter);
        if (role == Qt::FontRole) {
            auto font = col == 0 ? QApplication::font() : fixedFont();
            font.setBold(current);
            return font;
        }
        if (role == Qt::BackgroundRole && current)
            return QBrush(blend(QApplication::palette().color(QPalette::Base),
                                QApplication::palette().color(QPalette::Highlight), 24));
        if (role == Qt::ForegroundRole) {
            if (col == 0 && breakpoint) return QBrush(breakpointColor());
            if (col == 3 && row.mnemonic != QStringLiteral("DW") && row.mnemonic != QStringLiteral("DB"))
                return QBrush(syntaxColor());
        }
        if (role == Qt::ToolTipRole) {
            if (col == 0) return breakpoint ? QStringLiteral("Remove breakpoint (click)") :
                                              QStringLiteral("Set breakpoint (click)");
            if (current) return QStringLiteral("Current program counter");
        }
        if (role == Qt::AccessibleTextRole && col == 0)
            return breakpoint ? QStringLiteral("Breakpoint set") :
                   current ? QStringLiteral("Current instruction") : QStringLiteral("No breakpoint");
        return {};
    }
    std::optional<std::uint32_t> addressAt(const QModelIndex& index) const {
        if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) return std::nullopt;
        return rows_[static_cast<std::size_t>(index.row())].address;
    }
    int currentRow() const {
        const auto it = std::find_if(rows_.begin(), rows_.end(), [this](const auto& r) {
            return r.address == pc_;
        });
        return it == rows_.end() ? -1 : static_cast<int>(it - rows_.begin());
    }
    bool update(const DebugState& state, Chip8Profile profile, Quirks quirks,
                std::optional<std::uint32_t> breakpoint, bool hasRom) {
        const auto oldPc = pc_;
        const auto oldBreakpoint = breakpoint_;
        pc_ = state.program_counter;
        breakpoint_ = breakpoint;
        std::vector<Instruction> next;
        if (hasRom && !state.memory.empty()) {
            const auto memory = state.memory;
            const auto anchor = static_cast<std::uint32_t>(
                std::min<std::size_t>(pc_, memory.size() - 1));
            const bool canKeep = !rows_.empty() && pc_ >= rows_.front().address &&
                pc_ <= rows_.back().address && (profile == profile_);
            auto first = canKeep ? rows_.front().address : predecessor(memory, anchor, profile, 5);
            next = build(memory, first, profile, quirks);
            const auto current = std::find_if(next.begin(), next.end(),
                                             [this](const auto& r) { return r.address == pc_; });
            if (pc_ < memory.size() && current == next.end()) {
                // The PC may land on either halfword of overlapping code.
                first = predecessor(memory, anchor, profile, 5);
                next = build(memory, first, profile, quirks, pc_);
            }
        }
        profile_ = profile;
        const bool sameAddresses = rows_.size() == next.size() &&
            std::equal(rows_.begin(), rows_.end(), next.begin(), [](const auto& a, const auto& b) {
                return a.address == b.address;
            });
        if (!sameAddresses) {
            beginResetModel();
            rows_ = std::move(next);
            endResetModel();
        } else if (rows_ != next || oldPc != pc_ || oldBreakpoint != breakpoint_) {
            rows_ = std::move(next);
            if (rowCount()) emit dataChanged(index(0, 0), index(rowCount() - 1, 4));
        }
        return oldPc != pc_ || !sameAddresses;
    }
private:
    static std::uint32_t predecessor(std::span<const std::uint8_t> memory, std::uint32_t pc,
                                     Chip8Profile profile, int count) {
        auto address = pc;
        const unsigned lower = pc >= 0x200 ? 0x200 : 0;
        for (int i = 0; i < count && address >= lower + 2; ++i) {
            if (profile == Chip8Profile::XoChip && address >= lower + 4 &&
                hasWord(memory, address - 4) && word(memory, address - 4) == 0xF000)
                address -= 4;
            else address -= 2;
        }
        return address;
    }
    static std::vector<Instruction> build(std::span<const std::uint8_t> memory,
                                           std::uint32_t address, Chip8Profile profile, Quirks quirks,
                                           std::optional<std::uint32_t> forcePc = std::nullopt) {
        std::vector<Instruction> rows;
        rows.reserve(128);
        while (rows.size() < 128 && address < memory.size()) {
            auto row = decode(memory, address, profile, quirks);
            if (forcePc && address < *forcePc && address + row.size > *forcePc) {
                row.size = *forcePc - address;
                row.bytes = row.bytes.left(static_cast<qsizetype>(row.size * 2));
                row.mnemonic = QStringLiteral("DW");
                row.operands = QStringLiteral("$") + row.bytes;
            }
            address += row.size;
            rows.push_back(std::move(row));
        }
        return rows;
    }
    std::vector<Instruction> rows_;
    std::uint32_t pc_{std::numeric_limits<std::uint32_t>::max()};
    std::optional<std::uint32_t> breakpoint_;
    Chip8Profile profile_{Chip8Profile::Modern};
};

class MemoryModel final : public QAbstractTableModel {
public:
    static constexpr int WideColumns = 16;
    static constexpr int NarrowColumns = 8;
    explicit MemoryModel(QObject* parent) : QAbstractTableModel(parent) {}
    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>((memory_.size() + columns_ - 1) / columns_);
    }
    int columnCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : columns_ + 2;
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
        if (section == 0) return QStringLiteral("Address");
        if (section == columns_ + 1) return QStringLiteral("ASCII");
        return QStringLiteral("+") + hex(section - 1, 1);
    }
    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) return {};
        const auto base = static_cast<std::size_t>(index.row()) * columns_;
        const auto column = index.column();
        if (role == Qt::FontRole) return fixedFont();
        if (role == Qt::TextAlignmentRole && column > 0 && column <= columns_)
            return int(Qt::AlignCenter);
        if (role == Qt::DisplayRole) {
            if (column == 0) return hex(static_cast<std::uint32_t>(base));
            if (column == columns_ + 1) {
                QString ascii;
                for (auto i = base; i < std::min(base + columns_, memory_.size()); ++i) {
                    const auto c = memory_[i];
                    ascii += c >= 32 && c < 127 ? QChar(c) : QLatin1Char('.');
                }
                return ascii;
            }
            const auto address = base + static_cast<std::size_t>(column - 1);
            return address < memory_.size() ? QVariant(formatByte(memory_[address])) : QVariant();
        }
        if (column > 0 && column <= columns_) {
            const auto address = base + static_cast<std::size_t>(column - 1);
            if (address >= memory_.size()) return {};
            if (role == Qt::BackgroundRole && address == index_)
                return QBrush(blend(QApplication::palette().color(QPalette::Base),
                                    QApplication::palette().color(QPalette::Highlight), 28));
            if (role == Qt::ForegroundRole && memory_[address] == 0)
                return QBrush(QApplication::palette().color(QPalette::PlaceholderText));
            if (role == Qt::ToolTipRole) return QStringLiteral("0x") + hex(static_cast<std::uint32_t>(address));
        }
        return {};
    }
    QModelIndex addressIndex(std::uint32_t address) const {
        if (address >= memory_.size()) return {};
        return index(static_cast<int>(address / columns_), static_cast<int>(address % columns_) + 1);
    }
    void update(std::span<const std::uint8_t> input, std::uint16_t indexRegister) {
        const auto oldIndex = index_;
        index_ = indexRegister;
        if (input.size() != memory_.size()) {
            beginResetModel();
            memory_.assign(input.begin(), input.end());
            endResetModel();
            return;
        }
        std::size_t first = input.size(), last = 0;
        for (std::size_t i = 0; i < input.size(); ++i) {
            if (memory_[i] != input[i]) {
                memory_[i] = input[i];
                first = std::min(i, first);
                last = i;
            }
        }
        if (first < input.size())
            emit dataChanged(index(static_cast<int>(first / columns_), 0),
                             index(static_cast<int>(last / columns_), columns_ + 1));
        if (oldIndex != index_) {
            const auto previous = addressIndex(oldIndex), current = addressIndex(index_);
            if (previous.isValid()) emit dataChanged(previous, previous);
            if (current.isValid()) emit dataChanged(current, current);
        }
    }
    int columns() const { return columns_; }
    void setColumns(int count) {
        if (columns_ == count) return;
        beginResetModel();
        columns_ = count;
        endResetModel();
    }
private:
    int columns_{WideColumns};
    std::vector<std::uint8_t> memory_;
    std::uint16_t index_{};
};

void configureTable(QTableView* table) {
    table->setAlternatingRowColors(false);
    table->setShowGrid(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(std::max(22, table->fontMetrics().height() + 7));
    table->horizontalHeader()->setHighlightSections(false);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setMinimumSectionSize(18);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    table->setFrameShape(QFrame::NoFrame);
}

QLabel* heading(const QString& title, QWidget* parent) {
    auto* label = new QLabel(title, parent);
    auto font = label->font();
    font.setBold(true);
    label->setFont(font);
    return label;
}

QTableWidgetItem* valueItem(const QString& value = QString()) {
    auto* item = new QTableWidgetItem(value);
    item->setFont(fixedFont());
    item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    return item;
}

void setCell(QTableWidget* table, int row, int col, const QString& value, bool changed = false) {
    auto* item = table->item(row, col);
    if (item->text() != value) item->setText(value);
    item->setForeground(QBrush(changed ? changedColor() : QApplication::palette().color(QPalette::Text)));
}

void setValue(QLabel* label, const QString& value, bool changed) {
    if (label->text() != value) label->setText(value);
    auto palette = label->palette();
    palette.setColor(QPalette::WindowText, changed ? changedColor() :
                                                   QApplication::palette().color(QPalette::WindowText));
    label->setPalette(palette);
}

enum class ToolIcon { Play, Pause, Step, Tick, Rewind };

QIcon toolIcon(ToolIcon kind) {
    QPixmap pixmap(32, 32);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const auto color = QApplication::palette().color(QPalette::ButtonText);
    p.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    switch (kind) {
    case ToolIcon::Play:
        p.setBrush(color);
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF{QPointF(5, 3), QPointF(12, 8), QPointF(5, 13)});
        break;
    case ToolIcon::Pause:
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(4.5, 3, 2.6, 10), .4, .4);
        p.drawRoundedRect(QRectF(9, 3, 2.6, 10), .4, .4);
        break;
    case ToolIcon::Step:
        p.drawPolyline(QPolygonF{QPointF(4, 3), QPointF(10, 8), QPointF(4, 13)});
        p.drawLine(QPointF(12.5, 3.5), QPointF(12.5, 12.5));
        break;
    case ToolIcon::Tick:
        p.drawEllipse(QRectF(2.5, 2.5, 11, 11));
        p.drawLine(QPointF(8, 5), QPointF(8, 8));
        p.drawLine(QPointF(8, 8), QPointF(10, 9));
        break;
    case ToolIcon::Rewind:
        p.drawPolyline(QPolygonF{QPointF(8, 4), QPointF(3, 8), QPointF(8, 12)});
        p.drawPolyline(QPolygonF{QPointF(13, 4), QPointF(8, 8), QPointF(13, 12)});
        break;
    }
    p.end();
    return QIcon(pixmap);
}

QAction* action(QToolBar* toolbar, ToolIcon icon, const QString& text,
                const QString& description) {
    auto* result = toolbar->addAction(toolIcon(icon), text);
    result->setToolTip(description);
    result->setStatusTip(description);
    return result;
}
} // namespace

struct Debugger::Ui {
    QTimer* refreshTimer{};
    QSplitter* vertical{};
    QSplitter* upper{};
    QWidget* disassembly{};
    QWidget* cpu{};
    QTabWidget* compact{};
    int layoutMode{-1};
    QAction* run{};
    QAction* step{};
    QAction* tick{};
    QAction* rewind{};
    QAction* toggleBreakpoint{};
    QLabel* status{};
    QLabel* fault{};
    QLabel* pc{};
    QLabel* index{};
    QLabel* sp{};
    QLabel* delay{};
    QLabel* sound{};
    QLabel* breakpoint{};
    QTableView* code{};
    CodeModel* codeModel{};
    QTableWidget* registers{};
    QLabel* registerHeading{};
    QTabWidget* tabs{};
    QTableView* memory{};
    MemoryModel* memoryModel{};
    QLineEdit* address{};
    QLabel* memoryHint{};
    QTableWidget* stack{};
    QLabel* stackHint{};
    std::optional<DebugState> previous;
    bool memoryNeedsAnchor{true};
};

Debugger::Debugger(Session& session, QWidget* parent)
    : QWidget(parent), ui_(std::make_unique<Ui>()), session_(session) {
    auto& u = *ui_;
    setObjectName(QStringLiteral("chip8Debugger"));
    setAccessibleName(QStringLiteral("Debugger"));
    setMinimumSize(420, 260);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(5);

    auto* toolbar = new QToolBar(QStringLiteral("Execution"), this);
    toolbar->setObjectName(QStringLiteral("debugExecutionToolbar"));
    toolbar->setIconSize(QSize(16, 16));
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->setMovable(false);
    u.run = action(toolbar, ToolIcon::Pause, QStringLiteral("Pause"), QStringLiteral("Pause or resume execution"));
    u.step = action(toolbar, ToolIcon::Step, QStringLiteral("Step"), QStringLiteral("Execute one instruction while paused"));
    u.tick = action(toolbar, ToolIcon::Tick, QStringLiteral("Tick"), QStringLiteral("Advance the 60 Hz timers once"));
    u.rewind = action(toolbar, ToolIcon::Rewind, QStringLiteral("Rewind"), QStringLiteral("Restore the previous snapshot"));
    toolbar->addSeparator();
    u.status = new QLabel(QStringLiteral("No ROM"), toolbar);
    u.status->setObjectName(QStringLiteral("debugStatus"));
    u.status->setMargin(4);
    toolbar->addWidget(u.status);
    root->addWidget(toolbar);

    u.fault = new QLabel(this);
    u.fault->setObjectName(QStringLiteral("debugFault"));
    u.fault->setTextFormat(Qt::PlainText);
    u.fault->setWordWrap(true);
    u.fault->setMaximumHeight(u.fault->fontMetrics().height() * 2 + 8);
    u.fault->hide();
    root->addWidget(u.fault);

    auto* vertical = u.vertical = new QSplitter(Qt::Vertical, this);
    vertical->setObjectName(QStringLiteral("debugVerticalSplitter"));
    vertical->setChildrenCollapsible(false);
    auto* upper = u.upper = new QSplitter(Qt::Horizontal, vertical);
    upper->setObjectName(QStringLiteral("debugUpperSplitter"));
    upper->setChildrenCollapsible(false);

    auto* disassembly = u.disassembly = new QWidget(upper);
    auto* disLayout = new QVBoxLayout(disassembly);
    disLayout->setContentsMargins(6, 3, 4, 3);
    disLayout->setSpacing(5);
    auto* disHead = new QHBoxLayout;
    disHead->addWidget(heading(QStringLiteral("Disassembly"), disassembly));
    disHead->addStretch();
    auto* goPc = new QToolButton(disassembly);
    goPc->setText(QStringLiteral("Go to PC"));
    goPc->setAutoRaise(true);
    goPc->setToolTip(QStringLiteral("Scroll to the current instruction"));
    disHead->addWidget(goPc);
    disLayout->addLayout(disHead);
    u.code = new QTableView(disassembly);
    u.code->setObjectName(QStringLiteral("debugDisassembly"));
    u.code->setAccessibleName(QStringLiteral("Disassembly instructions"));
    u.codeModel = new CodeModel(u.code);
    u.code->setModel(u.codeModel);
    u.code->viewport()->installEventFilter(this);
    configureTable(u.code);
    u.code->setSelectionBehavior(QAbstractItemView::SelectRows);
    auto* codeHeader = u.code->horizontalHeader();
    codeHeader->setSectionResizeMode(QHeaderView::Interactive);
    codeHeader->setSectionResizeMode(0, QHeaderView::Fixed);
    codeHeader->setStretchLastSection(true);
    u.code->setColumnWidth(0, 24);
    u.code->setColumnWidth(1, 74);
    u.code->setColumnWidth(2, 101);
    u.code->setColumnWidth(3, 94);
    disLayout->addWidget(u.code, 1);
    u.breakpoint = new QLabel(QStringLiteral("No breakpoint · click the left gutter to set one"), disassembly);
    u.breakpoint->setTextFormat(Qt::PlainText);
    u.breakpoint->setWordWrap(true);
    disLayout->addWidget(u.breakpoint);

    auto* cpu = u.cpu = new QWidget(upper);
    cpu->setMinimumWidth(184);
    auto* cpuLayout = new QVBoxLayout(cpu);
    cpuLayout->setContentsMargins(5, 3, 6, 3);
    cpuLayout->setSpacing(5);
    cpuLayout->addWidget(heading(QStringLiteral("CPU"), cpu));
    auto* details = new QGridLayout;
    details->setContentsMargins(0, 2, 0, 2);
    details->setHorizontalSpacing(8);
    details->setVerticalSpacing(3);
    const auto stat = [&](const QString& label, int row, int col) {
        details->addWidget(new QLabel(label, cpu), row, col * 2);
        auto* value = new QLabel(QStringLiteral("—"), cpu);
        value->setFont(fixedFont());
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        details->addWidget(value, row, col * 2 + 1);
        return value;
    };
    u.pc = stat(QStringLiteral("PC"), 0, 0);
    u.index = stat(QStringLiteral("I"), 0, 1);
    u.delay = stat(QStringLiteral("DT"), 1, 0);
    u.sound = stat(QStringLiteral("ST"), 1, 1);
    u.sp = stat(QStringLiteral("SP"), 2, 0);
    cpuLayout->addLayout(details);
    u.registerHeading = heading(QStringLiteral("Registers"), cpu);
    cpuLayout->addWidget(u.registerHeading);
    u.registers = new QTableWidget(8, 4, cpu);
    u.registers->setObjectName(QStringLiteral("debugRegisters"));
    u.registers->setAccessibleName(QStringLiteral("CPU registers"));
    configureTable(u.registers);
    u.registers->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    cpuLayout->addWidget(u.registers, 1);
    upper->setStretchFactor(0, 3);
    upper->setStretchFactor(1, 2);
    upper->setSizes({520, 250});

    u.tabs = new QTabWidget(vertical);
    u.tabs->setObjectName(QStringLiteral("debugDataTabs"));
    u.tabs->setDocumentMode(true);
    auto* memoryPage = new QWidget(u.tabs);
    auto* memoryLayout = new QVBoxLayout(memoryPage);
    memoryLayout->setContentsMargins(6, 5, 6, 3);
    memoryLayout->setSpacing(5);
    auto* memoryControls = new QHBoxLayout;
    auto* addressLabel = new QLabel(QStringLiteral("Address:"), memoryPage);
    u.address = new QLineEdit(memoryPage);
    u.address->setObjectName(QStringLiteral("debugMemoryAddress"));
    u.address->setAccessibleName(QStringLiteral("Memory address in hexadecimal"));
    u.address->setFont(fixedFont());
    u.address->setPlaceholderText(QStringLiteral("0200"));
    u.address->setMaxLength(6);
    u.address->setMaximumWidth(108);
    u.address->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("(?:0[xX])?[0-9a-fA-F]{1,4}")), u.address));
    addressLabel->setBuddy(u.address);
    auto* jump = new QPushButton(QStringLiteral("Go"), memoryPage);
    jump->setAutoDefault(false);
    auto* goI = new QToolButton(memoryPage);
    goI->setText(QStringLiteral("I"));
    goI->setAutoRaise(true);
    goI->setToolTip(QStringLiteral("Go to the index register address"));
    auto* memPc = new QToolButton(memoryPage);
    memPc->setText(QStringLiteral("PC"));
    memPc->setAutoRaise(true);
    memPc->setToolTip(QStringLiteral("Go to the program counter address"));
    memoryControls->addWidget(addressLabel);
    memoryControls->addWidget(u.address);
    memoryControls->addWidget(jump);
    memoryControls->addWidget(goI);
    memoryControls->addWidget(memPc);
    memoryControls->addStretch();
    u.memoryHint = new QLabel(memoryPage);
    u.memoryHint->setTextFormat(Qt::PlainText);
    memoryControls->addWidget(u.memoryHint);
    memoryLayout->addLayout(memoryControls);

    u.memory = new QTableView(memoryPage);
    u.memory->setObjectName(QStringLiteral("debugHexMemory"));
    u.memory->setAccessibleName(QStringLiteral("Hexadecimal memory"));
    u.memoryModel = new MemoryModel(u.memory);
    u.memory->setModel(u.memoryModel);
    u.memory->viewport()->installEventFilter(this);
    configureTable(u.memory);
    u.memory->setSelectionBehavior(QAbstractItemView::SelectItems);
    auto* memoryHeader = u.memory->horizontalHeader();
    memoryHeader->setSectionResizeMode(QHeaderView::Interactive);
    memoryHeader->setStretchLastSection(true);
    u.memory->setColumnWidth(0, 76);
    for (int i = 1; i <= MemoryModel::WideColumns; ++i)
        u.memory->setColumnWidth(i, std::max(28, QFontMetrics(fixedFont()).horizontalAdvance(QStringLiteral("FF")) + 14));
    u.memory->setColumnWidth(MemoryModel::WideColumns + 1, QFontMetrics(fixedFont()).horizontalAdvance(QStringLiteral("................")) + 20);
    memoryLayout->addWidget(u.memory, 1);
    u.tabs->addTab(memoryPage, QStringLiteral("Memory"));

    auto* stackPage = new QWidget(u.tabs);
    auto* stackLayout = new QVBoxLayout(stackPage);
    stackLayout->setContentsMargins(6, 5, 6, 3);
    u.stackHint = new QLabel(stackPage);
    stackLayout->addWidget(u.stackHint);
    u.stack = new QTableWidget(0, 3, stackPage);
    u.stack->setObjectName(QStringLiteral("debugStack"));
    configureTable(u.stack);
    u.stack->setHorizontalHeaderLabels(
        {QStringLiteral("Slot"), QStringLiteral("Return address"), QStringLiteral("State")});
    u.stack->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    u.stack->horizontalHeader()->setStretchLastSection(true);
    u.stack->setSelectionBehavior(QAbstractItemView::SelectRows);
    stackLayout->addWidget(u.stack, 1);
    u.tabs->addTab(stackPage, QStringLiteral("Stack"));
    vertical->setStretchFactor(0, 3);
    vertical->setStretchFactor(1, 2);
    vertical->setSizes({340, 210});
    root->addWidget(vertical, 1);
    u.compact = new QTabWidget(this);
    u.compact->setObjectName(QStringLiteral("debugCompactTabs"));
    u.compact->setDocumentMode(true);
    u.compact->hide();
    root->addWidget(u.compact, 1);

    const auto toggle = [this](const QModelIndex& modelIndex) {
        const auto address = ui_->codeModel->addressAt(modelIndex);
        if (!address || !session_.hasRom()) return;
        const auto state = session_.chip().debug_state();
        if (!hasWord(state.memory, *address)) return;
        session_.setBreakpoint(session_.breakpoint() == address ? std::nullopt : address);
        refresh();
    };
    connect(u.code, &QTableView::clicked, this, [toggle](const QModelIndex& index) {
        if (index.column() == 0) toggle(index);
    });
    u.toggleBreakpoint = new QAction(QStringLiteral("Toggle breakpoint here"), u.code);
    u.toggleBreakpoint->setShortcut(QKeySequence(Qt::Key_Space));
    u.toggleBreakpoint->setShortcutContext(Qt::WidgetShortcut);
    u.code->addAction(u.toggleBreakpoint);
    u.code->setContextMenuPolicy(Qt::ActionsContextMenu);
    connect(u.toggleBreakpoint, &QAction::triggered, this, [this, toggle] {
        toggle(ui_->code->currentIndex());
    });
    connect(goPc, &QToolButton::clicked, this, [this] {
        const auto row = ui_->codeModel->currentRow();
        if (row >= 0) ui_->code->scrollTo(ui_->codeModel->index(row, 1), QAbstractItemView::PositionAtCenter);
    });
    connect(u.run, &QAction::triggered, this, [this] { session_.togglePause(); refresh(); });
    connect(u.step, &QAction::triggered, this, [this] { session_.step(); refresh(); });
    connect(u.tick, &QAction::triggered, this, [this] { session_.tick(); refresh(); });
    connect(u.rewind, &QAction::triggered, this, [this] { session_.rewind(); refresh(); });

    const auto navigate = [this](std::uint32_t address) {
        if (!session_.hasRom()) return;
        const auto state = session_.chip().debug_state();
        ui_->memoryModel->update(state.memory, state.index_register);
        const auto cell = ui_->memoryModel->addressIndex(address);
        if (!cell.isValid()) {
            ui_->memoryHint->setText(QStringLiteral("Address outside memory"));
            return;
        }
        ui_->memoryHint->clear();
        ui_->address->setText(hex(address));
        ui_->memory->setCurrentIndex(cell);
        ui_->memory->scrollTo(cell, QAbstractItemView::PositionAtCenter);
        ui_->memory->setFocus();
    };
    const auto manualJump = [this, navigate] {
        QString text = ui_->address->text().trimmed();
        if (text.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive)) text.remove(0, 2);
        bool valid = false;
        const auto address = text.toUInt(&valid, 16);
        if (valid) navigate(address);
        else ui_->memoryHint->setText(QStringLiteral("Enter a hex address"));
    };
    connect(jump, &QPushButton::clicked, this, manualJump);
    connect(u.address, &QLineEdit::returnPressed, this, manualJump);
    connect(goI, &QToolButton::clicked, this, [this, navigate] {
        navigate(session_.chip().debug_state().index_register);
    });
    connect(memPc, &QToolButton::clicked, this, [this, navigate] {
        navigate(session_.chip().debug_state().program_counter);
    });
    connect(u.tabs, &QTabWidget::currentChanged, this, [this] { refresh(); });
    connect(u.compact, &QTabWidget::currentChanged, this, [this] { scheduleRefresh(); });
    u.refreshTimer = new QTimer(this);
    u.refreshTimer->setSingleShot(true);
    u.refreshTimer->setInterval(50);
    connect(u.refreshTimer, &QTimer::timeout, this, [this] { refresh(); });
    connect(&session_, &Session::changed, this, [this] { scheduleRefresh(); });
    connect(&session_, &Session::romChanged, this, [this] {
        ui_->previous.reset();
        ui_->memoryNeedsAnchor = true;
        ui_->memoryHint->clear();
        scheduleRefresh();
    });
    arrange();
    refresh();
}

Debugger::~Debugger() = default;

void Debugger::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    arrange();
    ui_->previous.reset();
    refresh();
}

void Debugger::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    arrange();
}

void Debugger::arrange() {
    if (!ui_ || !ui_->compact) return;
    auto& u = *ui_;
    // Prefer simultaneous views when space permits. Small docks use full-width tabs.
    const int mode = (width() < 740 || (height() < 450 && width() < 920)) ? 2 :
                     height() < 450 ? 1 : 0;
    if (mode == u.layoutMode) return;
    const int pairs = mode == 2 ? 4 : 2;
    const int registerRows = 16 / pairs;
    u.registers->clearContents();
    u.registers->setRowCount(registerRows);
    u.registers->setColumnCount(pairs * 2);
    QStringList headers;
    for (int pair = 0; pair < pairs; ++pair) {
        headers << QStringLiteral("Reg") << QStringLiteral("Value");
        for (int row = 0; row < registerRows; ++row) {
            const auto registerIndex = static_cast<unsigned>(row + pair * registerRows);
            u.registers->setItem(row, pair * 2, valueItem(reg(registerIndex)));
            u.registers->setItem(row, pair * 2 + 1, valueItem(QStringLiteral("—")));
        }
    }
    u.registers->setHorizontalHeaderLabels(headers);
    u.registerHeading->setVisible(mode != 2);
    if (mode == 2) {
        u.vertical->hide();
        u.compact->addTab(u.disassembly, QStringLiteral("Disassembly"));
        u.compact->addTab(u.cpu, QStringLiteral("CPU"));
        u.compact->addTab(u.tabs, QStringLiteral("Memory / Stack"));
        u.compact->show();
    } else {
        if (u.layoutMode == 2) {
            u.compact->hide();
            while (u.compact->count()) u.compact->removeTab(0);
            u.upper->addWidget(u.disassembly);
            u.upper->addWidget(u.cpu);
            u.vertical->addWidget(u.upper);
            u.vertical->addWidget(u.tabs);
            u.disassembly->show();
            u.cpu->show();
            u.upper->show();
            u.tabs->show();
        }
        u.vertical->setOrientation(mode == 1 ? Qt::Horizontal : Qt::Vertical);
        u.upper->setSizes({560, 250});
        u.vertical->setSizes(mode == 1 ? QList<int>{650, 350} : QList<int>{340, 210});
        u.vertical->show();
    }
    u.layoutMode = mode;
    if (u.refreshTimer) scheduleRefresh();
}

bool Debugger::eventFilter(QObject* object, QEvent* event) {
    if (ui_ && ui_->memory && object == ui_->memory->viewport() && event->type() == QEvent::Resize)
        scheduleRefresh();
    if (ui_ && ui_->code && object == ui_->code->viewport() && event->type() == QEvent::Resize) {
        QTimer::singleShot(0, this, [this] {
            const auto row = ui_->codeModel->currentRow();
            if (row < 0 || !isVisible()) return;
            const auto index = ui_->codeModel->index(row, 1);
            if (!ui_->code->viewport()->rect().contains(ui_->code->visualRect(index)))
                ui_->code->scrollTo(index, QAbstractItemView::PositionAtCenter);
        });
    }
    return QWidget::eventFilter(object, event);
}

void Debugger::editBreakpoint() {
    if (!session_.hasRom()) return;
    const auto state = session_.chip().debug_state();
    const auto address = session_.breakpoint().value_or(state.program_counter);
    bool accepted = false;
    const auto entry = QInputDialog::getText(this, QStringLiteral("Breakpoint"),
        QStringLiteral("Instruction address (hex). Leave empty to clear."),
        QLineEdit::Normal, hex(address), &accepted).trimmed();
    if (!accepted) return;
    if (entry.isEmpty()) {
        session_.setBreakpoint(std::nullopt);
    } else {
        bool valid = false;
        const auto target = entry.toUInt(&valid, 16);
        const auto currentState = session_.chip().debug_state();
        if (!valid || entry.startsWith(QLatin1Char('-')) || !hasWord(currentState.memory, target)) {
            QMessageBox::warning(this, QStringLiteral("Invalid breakpoint"),
                                 QStringLiteral("Enter a hexadecimal address with room for an instruction."));
            return;
        }
        session_.setBreakpoint(target);
    }
    refresh();
}

void Debugger::scheduleRefresh() {
    if (isVisible() && ui_->refreshTimer && !ui_->refreshTimer->isActive()) ui_->refreshTimer->start();
}

void Debugger::refresh() {
    auto& u = *ui_;
    if (u.refreshTimer) u.refreshTimer->stop();
    const bool loaded = session_.hasRom();
    const auto& chip = session_.chip();
    const bool stopped = loaded && chip.stopped();
    const bool paused = session_.paused();
    const auto state = chip.debug_state();
    const auto activeBreakpoint = session_.breakpoint();
    u.run->setEnabled(loaded && !stopped);
    const auto runLabel = paused ? QStringLiteral("Resume") : QStringLiteral("Pause");
    if (u.run->text() != runLabel) {
        u.run->setText(runLabel);
        u.run->setIcon(toolIcon(paused ? ToolIcon::Play : ToolIcon::Pause));
    }
    u.step->setEnabled(loaded && !stopped);
    u.tick->setEnabled(loaded && !stopped);
    u.rewind->setEnabled(loaded && session_.historySize() > 0);
    u.toggleBreakpoint->setEnabled(loaded);
    u.status->setText(!loaded ? QStringLiteral("No ROM") :
        stopped ? (chip.fault().empty() ? QStringLiteral("Halted") : QStringLiteral("Fault")) :
        paused ? QStringLiteral("Paused") : QStringLiteral("Running"));
    u.fault->setVisible(stopped && !chip.fault().empty());
    if (u.fault->isVisible()) {
        auto faultPalette = u.fault->palette();
        faultPalette.setColor(QPalette::WindowText, breakpointColor());
        u.fault->setPalette(faultPalette);
        u.fault->setText(QString::fromStdString(chip.fault()));
        u.fault->setToolTip(QString::fromStdString(chip.fault()));
    }

    const auto changed = [loaded, &u](auto current, auto member) {
        return loaded && u.previous.has_value() && current != ((*u.previous).*member);
    };
    setValue(u.pc, loaded ? hex(state.program_counter) : QStringLiteral("—"),
             changed(state.program_counter, &DebugState::program_counter));
    setValue(u.index, loaded ? hex(state.index_register) : QStringLiteral("—"),
             changed(state.index_register, &DebugState::index_register));
    setValue(u.sp, loaded ? hex(state.stack_pointer, 2) : QStringLiteral("—"),
             changed(state.stack_pointer, &DebugState::stack_pointer));
    setValue(u.delay, loaded ? hex(state.delay_timer, 2) : QStringLiteral("—"),
             changed(state.delay_timer, &DebugState::delay_timer));
    setValue(u.sound, loaded ? hex(state.sound_timer, 2) : QStringLiteral("—"),
             changed(state.sound_timer, &DebugState::sound_timer));
    for (int r = 0; r < u.registers->rowCount(); ++r) {
        for (int c = 0; c < u.registers->columnCount() / 2; ++c) {
            const auto index = static_cast<std::size_t>(r + u.registers->rowCount() * c);
            const auto value = state.registers[index];
            setCell(u.registers, r, 2 * c + 1, loaded ? formatByte(value) : QStringLiteral("—"),
                    loaded && u.previous && u.previous->registers[index] != value);
        }
    }
    const bool pcMoved = u.codeModel->update(state, chip.profile(), chip.quirks(), activeBreakpoint, loaded);
    if (pcMoved) {
        const auto row = u.codeModel->currentRow();
        if (row >= 0) {
            const auto index = u.codeModel->index(row, 1);
            if (!u.code->viewport()->rect().contains(u.code->visualRect(index)))
                u.code->scrollTo(index, QAbstractItemView::PositionAtCenter);
        }
    }
    u.breakpoint->setText(activeBreakpoint ? QStringLiteral("Breakpoint at 0x%1 · one active").arg(hex(*activeBreakpoint)) :
                                           QStringLiteral("Click the left gutter to set a breakpoint"));
    if (u.tabs->isVisible() && u.tabs->currentIndex() == 0) {
        const int preferred = u.memory->viewport()->width() >= 710 ?
            MemoryModel::WideColumns : MemoryModel::NarrowColumns;
        if (u.memoryModel->columns() != preferred) {
            const auto current = u.memory->currentIndex();
            const auto oldColumns = u.memoryModel->columns();
            const auto address = current.isValid() ? static_cast<std::uint32_t>(
                current.row() * oldColumns + std::clamp(current.column() - 1, 0, oldColumns - 1)) :
                state.program_counter;
            u.memoryModel->setColumns(preferred);
            const bool narrow = preferred == MemoryModel::NarrowColumns;
            u.memory->setColumnWidth(0, narrow ? 60 : 76);
            for (int i = 1; i <= preferred; ++i)
                u.memory->setColumnWidth(i, std::max(narrow ? 22 : 28,
                    QFontMetrics(fixedFont()).horizontalAdvance(QStringLiteral("FF")) + (narrow ? 8 : 14)));
            u.memory->setColumnWidth(preferred + 1,
                QFontMetrics(fixedFont()).horizontalAdvance(QString(preferred, QLatin1Char('.'))) + 16);
            const auto cell = u.memoryModel->addressIndex(address);
            if (cell.isValid()) {
                u.memory->setCurrentIndex(cell);
                u.memory->scrollTo(cell, QAbstractItemView::PositionAtCenter);
            }
        }
        u.memoryModel->update(loaded ? state.memory : std::span<const std::uint8_t>(), state.index_register);
        if (!loaded) u.memoryHint->clear();
        else if (u.memoryNeedsAnchor) {
            u.memoryNeedsAnchor = false;
            const auto cell = u.memoryModel->addressIndex(state.program_counter);
            if (cell.isValid()) {
                u.address->setText(hex(state.program_counter));
                u.memory->setCurrentIndex(cell);
                u.memory->scrollTo(cell, QAbstractItemView::PositionAtTop);
            }
        }
    } else if (u.tabs->isVisible()) {
        const int count = loaded ? std::min<int>(state.stack_pointer, static_cast<int>(state.stack.size())) : 0;
        u.stackHint->setText(QStringLiteral("%1 / %2 stack entries").arg(count).arg(state.stack.size()));
        if (u.stack->rowCount() != count) {
            u.stack->setRowCount(count);
            for (int row = 0; row < count; ++row)
                for (int col = 0; col < 3; ++col)
                    if (!u.stack->item(row, col)) u.stack->setItem(row, col, valueItem());
        }
        for (int row = 0; row < count; ++row) {
            setCell(u.stack, row, 0, QString::number(row));
            setCell(u.stack, row, 1, hex(state.stack[static_cast<std::size_t>(row)]));
            setCell(u.stack, row, 2, row == count - 1 ? QStringLiteral("Top") : QString());
            u.stack->item(row, 2)->setFont(QApplication::font());
        }
    }
    if (loaded) {
        u.previous = state;
        u.previous->memory = {};
    } else {
        u.previous.reset();
    }
}
