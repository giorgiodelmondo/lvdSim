// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/about_info.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace lvd::gui {

QString programVersion() {
    return QStringLiteral(LVDSIM_GUI_VERSION); // gui/CMakeLists.txt
}

QString nvcVersionLine(const QString& output) {
    const QStringList lines = output.split(QLatin1Char('\n'));
    for (const QString& l : lines)
        if (const QString t = l.trimmed();
            t.startsWith(QLatin1String("lvdsim-kernel ")) ||
            t.startsWith(QLatin1String("nvc "), Qt::CaseInsensitive)) // other builds
            return t;
    return {};
}

QString findProgramDocument(const QString& programDir, const QString& fileName) {
    if (programDir.isEmpty())
        return {};
    for (const char* sub : {"docs", "../docs", "../Resources/docs", "../../../docs"}) {
        const QFileInfo f(QDir(programDir).filePath(QLatin1String(sub)), fileName);
        if (f.isFile())
            return QDir::cleanPath(f.absoluteFilePath());
    }
    return {};
}

QString headingAnchor(const QString& heading) {
    QString a;
    for (const QChar c : heading.trimmed().toLower()) {
        if (c == QLatin1Char(' '))
            a += QLatin1Char('-');
        else if (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_'))
            a += c;
    }
    return a;
}

QList<ThirdPartyPart> thirdPartyParts() {
    auto tr = [](const char* s) { return QCoreApplication::translate("lvd::gui::AboutDialog", s); };
    return {
        {QStringLiteral("NVC"), QStringLiteral("GPL-3.0-or-later"),
         tr("the simulator, by Nick Gasson and contributors; run as a separate program")},
        {QStringLiteral("Qt"), QStringLiteral("LGPL-3.0"), tr("the user interface, linked dynamically")},
        {QStringLiteral("fstapi"), QStringLiteral("MIT"),
         tr("reading and writing FST files, by Tony Bybell; contains LZ4 (BSD-2-Clause) and FastLZ (MIT)")},
        {QStringLiteral("zlib"), QStringLiteral("Zlib"), tr("compression, for FST files")},
    };
}

} // namespace lvd::gui
