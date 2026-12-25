// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include <vector>

namespace lvd::gui {

enum class VhdlToken { Keyword, Type, Comment, String, Character, Number, Attribute };

struct VhdlSpan {
    int start = 0;
    int length = 0;
    VhdlToken kind = VhdlToken::Keyword;
};

/// Splits one line of VHDL into coloured spans. Plain text (identifiers, operators) gets no span. `inBlock`
/// carries the state of a block comment (VHDL-2008) from one line to the next. Pure function, tested alone.
std::vector<VhdlSpan> tokenizeVhdlLine(const QString& line, bool& inBlock);

enum class SourceLanguage { Vhdl, Verilog };

/// Verilog for .v, .vh, .sv and .svh files, VHDL for every other name.
SourceLanguage sourceLanguageOf(const QString& fileName);

/// QSyntaxHighlighter on top of tokenizeVhdlLine and tokenizeVerilogLine. The colours follow the lightness of
/// the palette.
class SourceHighlighter : public QSyntaxHighlighter {
public:
    explicit SourceHighlighter(QTextDocument* document);

    /// Applies to text set from now on; the text on view is not coloured again.
    void setLanguage(SourceLanguage language) { language_ = language; }
    SourceLanguage language() const noexcept { return language_; }

protected:
    void highlightBlock(const QString& text) override;

private:
    SourceLanguage language_ = SourceLanguage::Vhdl;
    QTextCharFormat formats_[7];
};

} // namespace lvd::gui
