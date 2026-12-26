// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>

namespace lvd::gui {

/// Writes a file so that it holds either the new or the old bytes, whatever happens. Normally a complete
/// new file takes the place of the old one. On Windows that is refused while another program has the file
/// open: it is tried again for a short time, then the bytes are written into the file itself, with a copy of
/// the old ones beside it until that is done. Returns why it failed, empty on success.
QString replaceFile(const QString& path, const QByteArray& bytes);

} // namespace lvd::gui
