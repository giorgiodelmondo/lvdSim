// SPDX-License-Identifier: GPL-3.0-or-later
// Working with many rows of a WaveWidget: select all, copy and paste, find a row by its name.
#include "wave/wave_widget.hpp"

#include <lvdwave/display_edit.hpp>

#include <QClipboard>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMimeData>
#include <QRegularExpression>

#include <memory>

namespace lvd::gui {

using namespace lvd::wave;

namespace {
/// Copied rows in the layout format; beside it the clipboard has them as `add wave` commands, for an editor.
constexpr char kRowsMime[] = "application/x-lvdsim-wave-rows";
} // namespace

void WaveWidget::selectAllRows() {
    selectRange(0, rowCount() - 1);
}

bool WaveWidget::copyRows() const {
    const std::vector<ItemId> ids = normalizeSelection(model_, selectedItemIds());
    if (ids.empty())
        return false;
    DisplayModel picked;
    for (const ItemId id : ids)
        if (const DisplayItem* it = findItem(model_, id))
            picked.root().children.push_back(*it);
    auto mime = std::make_unique<QMimeData>();
    mime->setData(kRowsMime, QByteArray::fromStdString(picked.serialize()));
    mime->setText(QString::fromStdString(exportDoScript(picked)));
    QGuiApplication::clipboard()->setMimeData(mime.release());
    return true;
}

bool WaveWidget::clipboardHasRows() const {
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    return mime != nullptr && (mime->hasFormat(kRowsMime) ||
                               (mime->hasText() && mime->text().contains(QLatin1String("add wave"))));
}

std::size_t WaveWidget::pasteRows() {
    lastEditError_.clear();
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    DisplayModel picked;
    if (mime != nullptr && mime->hasFormat(kRowsMime)) {
        auto parsed = DisplayModel::parse(mime->data(kRowsMime).toStdString());
        if (parsed.ok())
            picked = std::move(parsed).value();
    } else if (mime != nullptr && mime->hasText()) {
        importDoScript(mime->text().toStdString(), picked, space_);
    }
    if (picked.root().children.empty()) {
        lastEditError_ = tr("The clipboard has no wave rows");
        emit editRejected(lastEditError_);
        return 0;
    }
    // Below the last selected row, in its group; at the end without a selection.
    ItemId parent = kTopLevel;
    std::size_t index = kAppend;
    if (const std::vector<ItemId> norm = normalizeSelection(model_, selectedItemIds()); !norm.empty())
        if (const auto loc = locate(model_, norm.back())) {
            parent = loc->parent;
            index = loc->index + 1;
        }
    std::vector<ItemId> added;
    const bool ok = runEdit(
        tr("Paste"),
        [&](DisplayModel& m) {
            EditOutcome all;
            for (const DisplayItem& it : picked.root().children) {
                auto r = insertItem(m, parent, index == kAppend ? kAppend : index + added.size(), it);
                if (!r.ok())
                    return r;
                added.push_back(it.id);
            }
            all.changed = true;
            all.created = added;
            return lvd::Result<EditOutcome>(all);
        },
        [&](const EditOutcome&) {
            selected_.clear();
            for (const ItemId id : added)
                selected_.push_back(RowKey{id, -1});
        });
    if (!ok)
        return 0;
    ensureRowVisible(rowOfItem(added.front()));
    return added.size();
}

bool WaveWidget::rowsKeyPress(QKeyEvent* e) {
    if (e->matches(QKeySequence::SelectAll)) {
        selectAllRows();
    } else if (e->matches(QKeySequence::Copy)) {
        copyRows();
    } else if (e->matches(QKeySequence::Paste)) {
        pasteRows();
    } else if (e->text() == QLatin1String("/")) {
        showRowSearch();
    } else {
        return false;
    }
    return true;
}

bool WaveWidget::findRowByName(const QString& text, int dir, bool fromHere) {
    const int n = rowCount();
    if (text.isEmpty() || n == 0)
        return false;
    // Part of the full name, or the whole of it with the wildcards * and ?.
    const bool glob = text.contains(QLatin1Char('*')) || text.contains(QLatin1Char('?'));
    const QRegularExpression re(
        QRegularExpression::wildcardToRegularExpression(text, QRegularExpression::NonPathWildcardConversion),
        QRegularExpression::CaseInsensitiveOption);
    const int start = anchorRow_ >= 0 && anchorRow_ < n ? anchorRow_ : (dir > 0 ? n - 1 : 0);
    for (int k = fromHere ? 0 : 1; k <= n; ++k) {
        const int row = ((start + dir * k) % n + n) % n;
        const QString name = QString::fromStdString(rowName(row));
        if (glob ? re.match(name).hasMatch() : name.contains(text, Qt::CaseInsensitive)) {
            selectRow(row);
            ensureRowVisible(row);
            return true;
        }
    }
    return false;
}

QLineEdit* WaveWidget::showRowSearch() {
    if (rowSearch_ == nullptr) {
        rowSearch_ = new QLineEdit(this);
        rowSearch_->setObjectName("rowSearch");
        rowSearch_->setPlaceholderText(tr("Find a row"));
        rowSearch_->setToolTip(
            tr("Part of a name, or a pattern with * and ?. Enter: next match, Shift+Enter: "
               "previous, Escape: close"));
        rowSearch_->setClearButtonEnabled(true);
        rowSearch_->installEventFilter(this);
        connect(rowSearch_, &QLineEdit::textEdited, this,
                [this](const QString& t) { markRowSearch(t.isEmpty() || findRowByName(t, +1, true)); });
    }
    rowSearch_->setGeometry(4, (kRulerHeight - 26) / 2, std::max(72, nameWidth_ - 8), 26);
    rowSearch_->show();
    rowSearch_->setFocus();
    rowSearch_->selectAll();
    return rowSearch_;
}

void WaveWidget::markRowSearch(bool found) {
    rowSearch_->setStyleSheet(found ? QString()
                                    : QStringLiteral("QLineEdit { background: #5a2424; color: white; }"));
    if (!found)
        emit navigationMessage(tr("No row is named like %1").arg(rowSearch_->text()));
}

bool WaveWidget::rowSearchKey(QKeyEvent* e) {
    switch (e->key()) {
    case Qt::Key_Escape:
        rowSearch_->hide();
        setFocus();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        markRowSearch(findRowByName(rowSearch_->text(), e->modifiers() & Qt::ShiftModifier ? -1 : +1, false));
        return true;
    default:
        return false;
    }
}

} // namespace lvd::gui
