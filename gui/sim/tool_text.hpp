// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>

namespace lvd::gui {

/// Text a child program wrote, one or more whole lines. nvc prints file names in the code page of the system
/// (on Windows usually not UTF-8) and source lines as they are in the file: each line is read as UTF-8 when
/// it is valid UTF-8, else in the local code page. CR LF becomes LF.
QString decodeToolText(const QByteArray& bytes);

} // namespace lvd::gui
