// SPDX-License-Identifier: GPL-3.0-or-later
// The wave window as a picture in a file: PNG, or PDF with shapes and text. A second widget that is never
// shown gets the rows, cursors and size of the picture and paints itself with the same code as the window, on
// the device of the file instead of through the tile cache.
#include "wave/wave_export.hpp"

#include "wave/tile_geometry.hpp"
#include "wave/wave_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPageSize>
#include <QPaintEngine>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace lvd::gui {

using namespace lvd::wave;

// ---------------------------------------------------------------------------------------------
// Colours

Palette Palette::light() {
    Palette p;
    p.background = Qt::white;
    p.grid = QColor(0xd4, 0xd4, 0xd4);
    p.high = p.low = QColor(0x00, 0x70, 0x20);
    p.bus = QColor(0x00, 0x50, 0x90);
    p.unknown = QColor(0xd0, 0x10, 0x10);
    p.highZ = QColor(0x20, 0x50, 0xd0);
    p.dense = QColor(0x80, 0x60, 0x00);
    p.analog = QColor(0xb0, 0x58, 0x00);
    p.notRecorded = QColor(0x90, 0x90, 0x90);
    p.text = QColor(0x18, 0x18, 0x18);
    p.cursor = QColor(0x90, 0x70, 0x00);
    p.cursor2 = QColor(0xa0, 0x20, 0xa0);
    p.selection = QColor(0xc8, 0xdc, 0xf8);
    p.divider = QColor(0xf4, 0xee, 0xd8);
    p.names = QColor(0xfa, 0xfa, 0xfa);
    p.ruler = QColor(0xf0, 0xf0, 0xf0);
    p.band = QColor(0xf6, 0xf6, 0xf8);
    p.faintText = QColor(0x70, 0x70, 0x70);
    p.rowLine = QColor(0xe6, 0xe6, 0xe6);
    p.activeTag = QColor(0xdc, 0xdc, 0xdc);
    p.noData = QColor(0, 0, 0, 12);
    return p;
}

QColor Palette::readable(QColor c) const {
    const auto luminance = [](const QColor& x) {
        return 0.299 * x.redF() + 0.587 * x.greenF() + 0.114 * x.blueF();
    };
    if (luminance(background) < 0.5)
        return c;
    constexpr double kDark = 0.38;
    const double l = luminance(c);
    if (l <= kDark)
        return c;
    const double f = kDark / l; // the hue stays
    return QColor::fromRgbF(static_cast<float>(c.redF() * f), static_cast<float>(c.greenF() * f),
                            static_cast<float>(c.blueF() * f), c.alphaF());
}

// ---------------------------------------------------------------------------------------------
// The picture

void WaveWidget::paintShapes(QPainter& p, const TileGeometry& g) {
    const bool pdf = p.device() != nullptr && p.paintEngine()->type() == QPaintEngine::Pdf;
    if (!pdf) {
        paintGeometry(p, g);
        return;
    }
    // Viewers smooth the borders of shapes, which leaves a bright seam between two that touch. Columns that
    // make one block become one shape, and opaque shapes reach a little below the next one.
    constexpr double kOverlap = 0.15;
    TileGeometry joined;
    joined.width = g.width;
    joined.height = g.height;
    joined.points = g.points;
    for (const Prim& q : g.prims) {
        if (q.kind == PrimKind::Rect && !joined.prims.empty()) {
            Prim& last = joined.prims.back();
            if (last.kind == PrimKind::Rect && last.x1 == q.x0 && last.y0 == q.y0 && last.y1 == q.y1 &&
                last.color.toQColor() == q.color.toQColor()) {
                last.x1 = q.x1;
                continue;
            }
        }
        joined.prims.push_back(q);
    }
    for (const Prim& q : joined.prims) {
        const QColor c = q.color.toQColor();
        const double o = q.color.a == 255 ? kOverlap : 0.0;
        if (q.kind == PrimKind::Rect) {
            p.fillRect(QRectF(q.x0, q.y0, q.x1 - q.x0 + o, q.y1 - q.y0 + o), c);
        } else {
            QPolygonF poly;
            for (std::uint32_t i = 0; i < q.count; ++i)
                poly << QPointF(joined.points[q.first + 2 * i], joined.points[q.first + 2 * i + 1]);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawPolygon(poly);
            p.setBrush(Qt::NoBrush);
        }
    }
}

std::unique_ptr<WaveWidget> WaveWidget::exportCopy(const WaveExportOptions& o, QString* error) const {
    const auto fail = [&](const QString& why) {
        if (error != nullptr)
            *error = why;
        return nullptr;
    };
    if (!store_)
        return fail(tr("there is no waveform to export"));

    // Time
    double t0 = view_.startTime, t1 = view_.endTime();
    if (o.range == WaveExportOptions::Range::Whole) {
        t0 = static_cast<double>(store_->startTime());
        t1 = static_cast<double>(spanEnd());
    } else if (o.range == WaveExportOptions::Range::FromTo) {
        t0 = std::max(0.0, std::min(o.from, o.to));
        t1 = std::max(o.from, o.to);
    } else if (o.range == WaveExportOptions::Range::Cursors) {
        if (cursors_.empty())
            return fail(tr("there are no cursors"));
        const auto [a, b] = std::minmax_element(cursors_.begin(), cursors_.end());
        const double margin = (*b - *a) * 0.01;
        t0 = std::max(0.0, *a - margin);
        t1 = *b + margin;
    }
    if (!(t1 > t0))
        return fail(tr("the time range is empty"));

    // Rows
    int top = 0, bottom = contentHeight();
    if (!o.allRows) {
        for (const Row& r : rows_)
            if (r.y + r.h <= scrollY_)
                top = r.y + r.h;
        const int end = scrollY_ + rowsBottom() - kRowsTop;
        for (const Row& r : rows_)
            if (r.y < end)
                bottom = r.y + r.h;
    }
    if (rows_.empty() || bottom <= top)
        return fail(tr("there are no rows to export"));

    auto copy = std::make_unique<WaveWidget>();
    WaveWidget& w = *copy;
    w.exporting_ = true;
    w.vbar_->hide();
    w.hbar_->hide();
    // The font is laid out for the pixels of the window, whatever the resolution of the device is.
    QFont f = font();
    if (const int px = QFontInfo(f).pixelSize(); px > 0)
        f.setPixelSize(px);
    w.setFont(f);
    if (o.light)
        w.palette_ = Palette::light();
    w.setMinimumSize(1, 1);
    w.nameWidth_ = nameWidth_;
    w.valueWidth_ = valueWidth_;
    w.resize(std::max(o.width, waveLeft() + 100), kRowsTop + bottom - top);
    w.nameLevels_ = nameLevels_;
    w.setStore(store_);
    for (const std::string& name : space_.datasetNames())
        w.space_.addDataset(name, space_.datasetShared(name));
    DisplayModel m = model_;
    const std::function<void(DisplayItem&)> recolour = [&](DisplayItem& it) {
        if (it.color)
            it.color = w.palette_.readable(QColor::fromRgb(*it.color)).rgb() & 0xFFFFFFu;
        for (DisplayItem& c : it.children)
            recolour(c);
    };
    recolour(m.root());
    w.setDisplayModel(std::move(m));
    w.finishDerivedRows();
    w.events_ = events_;
    w.cursors_ = cursors_;
    w.cursorInfo_ = cursorInfo_;
    w.activeCursor_ = activeCursor_;
    w.scrollY_ = top;
    w.view_.widthPx = w.waveWidth();
    w.autoFit_ = false;
    w.view_.startTime = t0;
    w.view_.timePerPixel = (t1 - t0) / w.view_.widthPx;
    return copy;
}

QImage WaveWidget::exportImage(const WaveExportOptions& o, QString* error) const {
    const auto w = exportCopy(o, error);
    if (!w)
        return {};
    const int scale = std::clamp(o.scale, 1, 8);
    const qint64 width = qint64(w->width()) * scale, height = qint64(w->height()) * scale;
    constexpr qint64 kMaxSide = 32000, kMaxPixels = 200'000'000;
    QImage img;
    if (width <= kMaxSide && height <= kMaxSide && width * height <= kMaxPixels)
        img = QImage(static_cast<int>(width), static_cast<int>(height), QImage::Format_RGB32);
    if (img.isNull()) {
        if (error != nullptr)
            *error = tr("an image of %1 x %2 pixels is too large: choose fewer rows, a smaller width or a "
                        "smaller scale, or a PDF")
                         .arg(width)
                         .arg(height);
        return {};
    }
    const int dotsPerMeter = static_cast<int>(std::lround(96.0 * scale / 0.0254));
    img.setDotsPerMeterX(dotsPerMeter);
    img.setDotsPerMeterY(dotsPerMeter);
    img.fill(w->palette_.background);
    QPainter p(&img);
    p.scale(scale, scale);
    p.setFont(w->font());
    w->paintAll(p);
    return img;
}

QString WaveWidget::exportPicture(const QString& path, const WaveExportOptions& o) const {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != QLatin1String("png") && suffix != QLatin1String("pdf"))
        return tr("the name of the picture must end in .png or .pdf");
    QString error;
    QSaveFile file(path); // an old picture stays when the new one fails
    const auto open = [&] { return file.open(QIODevice::WriteOnly) ? QString() : file.errorString(); };
    if (suffix == QLatin1String("png")) {
        const QImage img = exportImage(o, &error);
        if (img.isNull())
            return error;
        if (const QString why = open(); !why.isEmpty())
            return tr("cannot write %1: %2").arg(path, why);
        if (!img.save(&file, "PNG") || !file.commit())
            return tr("cannot write %1: %2").arg(path, file.errorString());
        return {};
    }
    const auto w = exportCopy(o, &error);
    if (!w)
        return error;
    if (const QString why = open(); !why.isEmpty())
        return tr("cannot write %1: %2").arg(path, why);
    {
        QPdfWriter pdf(&file);
        pdf.setCreator(QStringLiteral("lvdsim"));
        pdf.setResolution(96); // one unit is one pixel of the window
        // The largest page that viewers take is 200 inches; the picture is made smaller to fit.
        constexpr double kMaxPoints = 14400.0;
        const double points = 72.0 / 96.0;
        const double shrink = std::min(1.0, kMaxPoints / (points * std::max(w->width(), w->height())));
        pdf.setPageSize(QPageSize(QSizeF(w->width() * points * shrink, w->height() * points * shrink),
                                  QPageSize::Point, QString(), QPageSize::ExactMatch));
        pdf.setPageMargins(QMarginsF());
        QPainter p;
        if (!p.begin(&pdf))
            return tr("cannot write %1").arg(path);
        p.scale(shrink, shrink);
        p.setFont(w->font());
        w->paintAll(p);
        p.end();
    }
    if (!file.commit())
        return tr("cannot write %1: %2").arg(path, file.errorString());
    return {};
}

bool WaveWidget::showExportDialog() {
    lastEditError_.clear();
    const auto refuse = [this](const QString& why) {
        lastEditError_ = tr("The picture was not written: %1").arg(why);
        emit editRejected(lastEditError_);
        return false;
    };
    if (!store_ || rows_.empty())
        return refuse(tr("there are no rows to export"));
    WaveExportOptions start = exportOptions_;
    if (start.range != WaveExportOptions::Range::FromTo) {
        start.from = view_.startTime;
        start.to = view_.endTime();
    }
    const bool canCursors = cursorCount() > 1 && *std::min_element(cursors_.begin(), cursors_.end()) <
                                                     *std::max_element(cursors_.begin(), cursors_.end());
    WaveExportDialog dialog(start, store_->timescaleExponent(), canCursors, this);
    const bool accepted = exportRunner_ ? exportRunner_(dialog) : dialog.exec() == QDialog::Accepted;
    if (!accepted || !dialog.isValid())
        return false;
    exportOptions_ = dialog.options();
    QString file = dialog.file();
    if (file.isEmpty())
        file = QFileDialog::getSaveFileName(this, tr("Export waveform image"), {},
                                            tr("PDF, shapes and text (*.pdf);;PNG image (*.png)"));
    if (file.isEmpty())
        return false;
    if (QFileInfo(file).suffix().isEmpty())
        file += QStringLiteral(".pdf");
    if (const QString why = exportPicture(file, exportOptions_); !why.isEmpty())
        return refuse(why);
    emit navigationMessage(tr("%1 written").arg(file));
    return true;
}

// ---------------------------------------------------------------------------------------------
// The dialog

WaveExportDialog::WaveExportDialog(const WaveExportOptions& start, int timescaleExponent, bool canCursors,
                                   QWidget* parent)
    : QDialog(parent)
    , exponent_(timescaleExponent) {
    setObjectName("waveExportDialog");
    setWindowTitle(tr("Export Waveform Image"));
    setModal(true);
    using Range = WaveExportOptions::Range;

    range_ = new QComboBox(this);
    range_->setObjectName("rangeCombo");
    range_->addItem(tr("As in the window"), static_cast<int>(Range::Visible));
    range_->addItem(tr("Whole run"), static_cast<int>(Range::Whole));
    if (canCursors)
        range_->addItem(tr("Between the first and the last cursor"), static_cast<int>(Range::Cursors));
    range_->addItem(tr("From - to"), static_cast<int>(Range::FromTo));
    range_->setCurrentIndex(std::max(0, range_->findData(static_cast<int>(start.range))));
    from_ = new QLineEdit(QString::fromStdString(formatTime(start.from, exponent_)), this);
    from_->setObjectName("fromEdit");
    to_ = new QLineEdit(QString::fromStdString(formatTime(start.to, exponent_)), this);
    to_->setObjectName("toEdit");
    rows_ = new QComboBox(this);
    rows_->setObjectName("rowsCombo");
    rows_->addItems({tr("Rows in view"), tr("All rows")});
    rows_->setCurrentIndex(start.allRows ? 1 : 0);
    light_ = new QCheckBox(tr("Light colours, for paper"), this);
    light_->setObjectName("lightCheck");
    light_->setChecked(start.light);
    width_ = new QSpinBox(this);
    width_->setObjectName("widthSpin");
    width_->setRange(400, 10000);
    width_->setSuffix(tr(" px"));
    width_->setValue(start.width);
    width_->setToolTip(
        tr("Names and values included. A wider picture shows more detail, with smaller text once "
           "it is scaled to a page"));
    scale_ = new QSpinBox(this);
    scale_->setObjectName("scaleSpin");
    scale_->setRange(1, 8);
    scale_->setPrefix(tr("x "));
    scale_->setValue(start.scale);
    scale_->setToolTip(tr("PNG only: image pixels per pixel of the picture"));

    auto* form = new QFormLayout;
    form->addRow(tr("&Time:"), range_);
    form->addRow(tr("&From:"), from_);
    form->addRow(tr("T&o:"), to_);
    form->addRow(tr("&Rows:"), rows_);
    form->addRow(tr("&Width:"), width_);
    form->addRow(tr("PNG &scale:"), scale_);
    form->addRow(QString(), light_);
    message_ = new QLabel(this);
    message_->setObjectName("message");
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons_->setObjectName("buttonBox");
    buttons_->button(QDialogButtonBox::Ok)->setText(tr("Export..."));
    connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(message_);
    layout->addWidget(buttons_);

    connect(range_, &QComboBox::currentIndexChanged, this, [this] { check(); });
    for (QLineEdit* e : {from_, to_})
        connect(e, &QLineEdit::textChanged, this, [this] { check(); });
    check();
}

WaveExportOptions WaveExportDialog::options() const {
    WaveExportOptions o;
    o.range = static_cast<WaveExportOptions::Range>(range_->currentData().toInt());
    o.from = parseTime(from_->text().toStdString(), exponent_).value_or(0.0);
    o.to = parseTime(to_->text().toStdString(), exponent_).value_or(0.0);
    o.allRows = rows_->currentIndex() == 1;
    o.light = light_->isChecked();
    o.width = width_->value();
    o.scale = scale_->value();
    return o;
}

bool WaveExportDialog::isValid() const {
    if (static_cast<WaveExportOptions::Range>(range_->currentData().toInt()) !=
        WaveExportOptions::Range::FromTo)
        return true;
    const auto a = parseTime(from_->text().toStdString(), exponent_);
    const auto b = parseTime(to_->text().toStdString(), exponent_);
    return a && b && *a < *b;
}

void WaveExportDialog::check() {
    const bool typed = static_cast<WaveExportOptions::Range>(range_->currentData().toInt()) ==
                       WaveExportOptions::Range::FromTo;
    from_->setEnabled(typed);
    to_->setEnabled(typed);
    const bool ok = isValid();
    message_->setText(ok ? QString() : tr("Two times like 100 ns, the first one earlier"));
    buttons_->button(QDialogButtonBox::Ok)->setEnabled(ok);
}

} // namespace lvd::gui
