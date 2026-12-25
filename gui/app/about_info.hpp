// SPDX-License-Identifier: GPL-3.0-or-later
// What the program says about itself, and where its documents are (pure, without widgets).
#pragma once

#include <QString>
#include <QStringList>

namespace lvd::gui {

/// The version of lvdsim: project(VERSION) of the top-level CMakeLists.txt.
QString programVersion();

/// The version line in the output of `nvc --version`, empty when there is none.
QString nvcVersionLine(const QString& output);

/// The folder searched for a document of the program (`tutorial.md`, ...): docs/ next to the program, one
/// level up (bin/ layouts), or docs/ of the source tree for a program run from build/<preset>/bin. Returns
/// the file, empty when none has it.
QString findProgramDocument(const QString& programDir, const QString& fileName);

/// The anchor of a heading as links in Markdown files write it: "Tools > Compile" -> "tools--compile".
QString headingAnchor(const QString& heading);

struct ThirdPartyPart {
    QString name, licence, use;
};
/// The parts of other projects the program is made of (THIRD_PARTY_NOTICES.md).
QList<ThirdPartyPart> thirdPartyParts();

} // namespace lvd::gui
