// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QStringList>

#include <vector>

namespace lvd::gui {

/// A one-line JSON reply (`-json` mode of the fork, see docs/protocol.md). It is removed from the text.
struct JsonLine {
    QString text;   ///< the line, without the line end
    int prompt = 0; ///< how many prompts the shell had shown when it was printed: the reply belongs to
                    ///< the command sent after prompt number `prompt` (command index prompt - 1)
    qsizetype textOffset = 0; ///< where in FilteredOutput::text it was cut out
};

/// What came out of one chunk of the simulator's output.
struct FilteredOutput {
    QString text; ///< what to show in the transcript
    std::vector<QStringList>
        notices;                    ///< "@@lvd ..." lines from the command compatibility layer, as word lists
    std::vector<int> noticePrompts; ///< per notice, as JsonLine::prompt
    int prompts = 0;                ///< shell prompts seen: the shell is ready for the next command
    std::vector<JsonLine> replies;  ///< JSON replies, in order, cut out of `text`
};

/// Turns the raw output of `nvc -i` into transcript text. The shell wraps its prompt in the readline
/// markers 0x01 0x02, uses CR LF, and the command compatibility layer reports GUI relevant commands (add
/// wave) as lines starting with "@@lvd<key> " followed by a Tcl list. Those lines are removed from the text
/// and returned as notices. Lines that start with {"v": are replies of the `-json` commands and are returned
/// separately too, with the number of the prompt they follow. Both can also stand after text that the design
/// wrote without a line end. The echo of a quiet command (shell_queries.hpp) is dropped together with its
/// prompt, so that the text is the same as without the command. Chunks may end anywhere, even inside such a
/// line.
class OutputFilter {
public:
    FilteredOutput feed(const QByteArray& chunk);

    /// The shell repeats command number `index` (0 for the first) as `sent`; the text shows `shown` instead:
    /// the form a script would use, without the options the GUI added. Call it before the command is sent.
    void showCommandAs(int index, const QByteArray& sent, const QByteArray& shown);

    /// The key of this session in the notices: text that the design prints does not have it.
    void setKey(const QByteArray& key) { noticePrefix_ = "@@lvd" + key + " "; }

    static constexpr const char* kReplyPrefix = "{\"v\":";
    /// The prompt as the shell writes it (percent sign between readline markers).
    static const QByteArray& rawPrompt();

private:
    /// What the part of the present line that was already shown ends with.
    enum class LineState { Start, Text, Prompt, Command };

    QByteArray noticePrefix_ = "@@lvd ";
    QByteArray pending_; ///< a partial line that might still turn out to be a notice or a reply
    LineState lineState_ = LineState::Start;
    struct Echo {
        QByteArray sent, shown;
    };
    QMap<int, Echo> echoes_; ///< repeated commands still to come that are shown in another form
    int promptsTotal_ = 0; ///< prompts seen since the start
    int hiddenPrompts_ = 0; ///< prompts still to come that are not shown: they follow a quiet command
};

} // namespace lvd::gui
