// SPDX-License-Identifier: GPL-3.0-or-later
#include "sim/tool_text.hpp"

#include <QStringDecoder>

namespace lvd::gui {

QString decodeToolText(const QByteArray& bytes) {
    QString out;
    out.reserve(bytes.size());
    qsizetype pos = 0;
    while (pos < bytes.size()) {
        const qsizetype nl = bytes.indexOf('\n', pos);
        const qsizetype end = nl < 0 ? bytes.size() : nl + 1;
        const QByteArray line = bytes.mid(pos, end - pos);
        pos = end;
        QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
        const QString text = utf8(line);
        out += utf8.hasError() ? QString::fromLocal8Bit(line) : text;
    }
    return out.replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

} // namespace lvd::gui
