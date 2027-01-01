#include "framespanel.h"
#include "ui_framespanel.h"

#include <QClipboard>
#include <QFontDatabase>
#include <QHeaderView>
#include <QScrollBar>
#include <QShortcut>

// 每一列記住傳輸的開始與結束時間 (ps)
static constexpr int StartRole = Qt::UserRole;
static constexpr int EndRole = Qt::UserRole + 1;

FramesPanel::FramesPanel(QWidget* parent) : QWidget(parent), ui(std::make_unique<Ui::FramesPanel>()) {
    ui->setupUi(this);
    frames = ui->frames;
    search = ui->search;
    found = ui->found;

    frames->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    frames->header()->setSectionResizeMode(QHeaderView::ResizeToContents);

    connect(frames, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        showOnWave(item->data(0, StartRole).toDouble(), item->data(0, EndRole).toDouble());
    });
    connect(ui->prevButton, &QPushButton::clicked, this, [this] { find(-1); });
    connect(ui->nextButton, &QPushButton::clicked, this, [this] { find(1); });
    connect(search, &QLineEdit::returnPressed, this, [this] { find(1); });
    connect(search, &QLineEdit::textChanged, this, [this] {
        foundAt = -1;
        found->clear();
    });

    auto* copy = new QShortcut(QKeySequence::Copy, frames, nullptr, nullptr, Qt::WidgetShortcut);
    connect(copy, &QShortcut::activated, this, &FramesPanel::copySelection);
}

FramesPanel::~FramesPanel() = default;

void FramesPanel::setLogicView(LogicView* view) {
    logic = view;
}

/// 把波形捲到這次傳輸,左右各留一點空間
void FramesPanel::showOnWave(double startPs, double endPs) {
    const double margin = std::max((endPs - startPs) * 0.08, 1e6);
    logic->zoomTo(std::max(0.0, startPs - margin), endPs + margin);
}

void FramesPanel::copySelection() {
    QStringList lines;
    for (int i = 0; i < frames->topLevelItemCount(); i++) {
        const QTreeWidgetItem* item = frames->topLevelItem(i);
        if (item->isSelected()) lines << item->text(0) + '\t' + item->text(1);
    }
    QApplication::clipboard()->setText(lines.join('\n'));
}

void FramesPanel::restart() {
    foundAt = -1;
    found->clear();
    frames->clear();
    shownFrames = 0;
    shownCount = 0;
    refresh();
}

/// 只加入新的傳輸,最多保留最近 MaxRows 筆
void FramesPanel::refresh() {
    struct Row {
        double start, end;
        QString text;
    };
    std::vector<Row> rows;
    bool clearAll = false;       // 記錄已重來或新增太多,整份清單重新列出
    bool replaceLast = false;    // 最後一筆還在增加資料,需要換成新的內容

    logic->with([&](const LogicView::Source& source) {
        logic->feedBus(source);
        const BusDecoder& decoder = logic->bus();

        size_t total = decoder.frames.size();
        if (logic->frozen()) {   // 暫停顯示時,只列出暫停之前完成的傳輸
            const auto end = std::partition_point(decoder.frames.begin(), decoder.frames.end(),
                                                  [&](const BusFrame& f) { return double(f.end) <= logic->frozenPs; });
            total = size_t(end - decoder.frames.begin());
        }

        const bool lastShrank = shownFrames && total == shownFrames && decoder.frames[total - 1].count < shownCount;
        clearAll = total < shownFrames || lastShrank;
        if (clearAll) shownFrames = shownCount = 0;
        if (!total || (total == shownFrames && decoder.frames[total - 1].count == shownCount)) return;

        size_t first = shownFrames;
        if (first && decoder.frames[first - 1].count != shownCount) {
            first--;
            replaceLast = true;
        }
        if (total - first > size_t(MaxRows)) {
            first = total - size_t(MaxRows);
            replaceLast = false;
            clearAll = true;
        }
        for (size_t i = first; i < total; i++) {
            const BusFrame& f = decoder.frames[i];
            rows.push_back({double(f.start), double(f.end), LogicView::frameText(decoder, f)});
        }
        shownFrames = total;
        shownCount = decoder.frames[total - 1].count;
    });

    if (clearAll) frames->clear();
    if (rows.empty()) return;

    // 使用者停在最下方時才自動捲動
    const QScrollBar* bar = frames->verticalScrollBar();
    const bool atBottom = bar->value() >= bar->maximum() - 1;

    if (replaceLast && frames->topLevelItemCount()) {
        delete frames->takeTopLevelItem(frames->topLevelItemCount() - 1);
    }
    QList<QTreeWidgetItem*> items;
    for (const Row& row : rows) {
        auto* item = new QTreeWidgetItem({LogicView::formatTime(row.start, 1e6), row.text});
        item->setData(0, StartRole, row.start);
        item->setData(0, EndRole, row.end);
        items << item;
    }
    frames->addTopLevelItems(items);
    while (frames->topLevelItemCount() > MaxRows) delete frames->takeTopLevelItem(0);
    if (atBottom) frames->scrollToBottom();
}

bool FramesPanel::find(int step) {
    const QString wanted = search->text().simplified();
    const BusDecoder& decoder = logic->bus();
    const qint64 total = qint64(decoder.frames.size());
    if (wanted.isEmpty() || !total) {
        found->setText(wanted.isEmpty() ? "" : "沒有資料");
        return false;
    }
    if (foundAt >= total) foundAt = -1;

    for (qint64 k = 1; k <= total; k++) {
        qint64 i;
        if (foundAt >= 0) i = ((foundAt + step * k) % total + total) % total;    // 從上次的位置繼續,到底後繞回
        else i = step > 0 ? k - 1 : total - k;

        const BusFrame& f = decoder.frames[size_t(i)];
        if (logic->frozen() && double(f.end) > logic->frozenPs) continue;
        if (!LogicView::frameText(decoder, f).simplified().contains(wanted, Qt::CaseInsensitive)) continue;

        foundAt = i;
        showOnWave(double(f.start), double(f.end));
        found->setText(QStringLiteral("第 %1 / %2 筆").arg(i + 1).arg(total));

        // 清單只保留最近的資料,找得到才選取
        frames->clearSelection();
        for (int row = frames->topLevelItemCount() - 1; row >= 0; row--) {
            QTreeWidgetItem* item = frames->topLevelItem(row);
            if (item->data(0, StartRole).toDouble() != double(f.start)) continue;
            frames->setCurrentItem(item);
            frames->scrollToItem(item);
            break;
        }
        return true;
    }
    found->setText("找不到");
    return false;
}
