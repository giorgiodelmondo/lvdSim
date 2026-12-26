// SPDX-License-Identifier: GPL-3.0-or-later
#include "sim/output_filter.hpp"

#include "sim/shell_queries.hpp"
#include "sim/tool_text.hpp"

#include <lvdwave/wave_commands.hpp>

namespace lvd::gui {

const QByteArray& OutputFilter::rawPrompt() {
    static const QByteArray p = QByteArray("\x01\x02%\x01\x02 ", 6);
    return p;
}

void OutputFilter::showCommandAs(int index, const QByteArray& sent, const QByteArray& shown) {
    if (sent != shown)
        echoes_.insert(index, {sent, shown});
}

FilteredOutput OutputFilter::feed(const QByteArray& chunk) {
    FilteredOutput out;

    QByteArray data = pending_ + chunk;
    pending_.clear();

    // A CR LF pair cut in half by the end of this chunk is completed by the next one.
    if (data.endsWith('\r')) {
        pending_ = "\r";
        data.chop(1);
    }

    // A prompt that is cut in half by the end of this chunk is completed by the next one.
    for (int k = pending_.isEmpty() ? rawPrompt().size() - 1 : 0; k >= 1; --k) {
        if (data.endsWith(rawPrompt().left(k))) {
            pending_ = rawPrompt().left(k);
            data.chop(k);
            break;
        }
    }

    // So is a UTF-8 character: cut, its line would be taken for text in the local code page.
    if (pending_.isEmpty()) {
        for (qsizetype k = 1; k <= 3 && k <= data.size(); ++k) {
            const auto c = static_cast<unsigned char>(data.at(data.size() - k));
            if (c < 0x80)
                break;
            const int length = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 0;
            if (length > k) {
                pending_ = data.right(k);
                data.chop(k);
            }
            if (length > 0)
                break;
        }
    }

    // Prompts become a marker byte, so that their position survives; they are shown as "% ".
    const char marker = '\x03';
    for (int pos = 0; (pos = data.indexOf(rawPrompt(), pos)) >= 0; pos += rawPrompt().size())
        ++out.prompts;
    promptsTotal_ += out.prompts;
    data.replace(rawPrompt(), QByteArray(1, marker));
    data.replace(QByteArray("\x01", 1), QByteArray());
    data.replace(QByteArray("\x02", 1), QByteArray());
    data.replace("\r\n", "\n");
    auto show = [this, marker](QByteArray b) {
        for (qsizetype at = 0; hiddenPrompts_ > 0 && (at = b.indexOf(marker, at)) >= 0; --hiddenPrompts_)
            b.remove(at, 1);
        return decodeToolText(b.replace(QByteArray(1, marker), "% "));
    };

    const QByteArray& prefix = noticePrefix_;
    const QByteArray json(kReplyPrefix);
    const QByteArray quiet(kQuietPrefix);

    // Where a notice or a reply starts in `line`, or -1. The simulator's own text can stand in front of it
    // when the design wrote a line without an end. After a prompt it must follow at once: other text there is
    // the repeated command, which may contain the prefixes too. `complete`: the line has its end; otherwise
    // what could still become a notice or a reply counts as well. The echo of a quiet command is special too,
    // but only where a command is repeated: right after a prompt.
    auto findSpecial = [&](const QByteArray& line, bool complete) -> qsizetype {
        auto startsAt = [&](qsizetype pos) {
            const QByteArrayView rest = QByteArrayView(line).sliced(pos);
            if (rest.contains(marker))
                return false;
            const bool alone = pos == 0 ? lineState_ != LineState::Text : line.at(pos - 1) == marker;
            if (alone && (rest.startsWith(quiet) || (!complete && quiet.startsWith(rest))))
                return true;
            const bool isJson = rest.startsWith(json);
            const bool whole = isJson || rest.startsWith(prefix);
            const bool begun = !complete && (prefix.startsWith(rest) || json.startsWith(rest));
            if (!whole && !begun)
                return false;
            return !complete || !isJson || alone || rest.endsWith('}');
        };
        LineState state = lineState_;
        for (qsizetype i = 0; i < line.size(); ++i) {
            if (line.at(i) == marker) {
                state = LineState::Prompt;
                continue;
            }
            if (state != LineState::Command &&
                (line.at(i) == prefix.at(0) || line.at(i) == json.at(0) || line.at(i) == quiet.at(0)) &&
                startsAt(i))
                return i;
            if (state == LineState::Prompt)
                state = LineState::Command;
            else if (state == LineState::Start)
                state = LineState::Text;
        }
        return -1;
    };
    auto advance = [&](const QByteArray& shown) {
        for (const char c : shown) {
            if (c == marker)
                lineState_ = LineState::Prompt;
            else if (lineState_ == LineState::Prompt)
                lineState_ = LineState::Command;
            else if (lineState_ == LineState::Start)
                lineState_ = LineState::Text;
        }
    };

    // The repeated command at the end of a line (kernels before 0.3 write it after the output of the command,
    // so text may stand in front of it) in the form to show.
    int promptsBefore = promptsTotal_ - out.prompts; // the line starts after this many prompts
    auto asShown = [&](QByteArray line) {
        const auto echo = echoes_.constFind(promptsBefore + static_cast<int>(line.count(marker)) - 1);
        if (echo != echoes_.constEnd() && line.endsWith(echo->sent)) {
            line.chop(echo->sent.size());
            line += echo->shown;
            echoes_.erase(echo);
        }
        return line;
    };

    int start = 0;
    for (;;) {
        const int nl = data.indexOf('\n', start);
        if (nl < 0)
            break;
        const QByteArray line = data.mid(start, nl - start);
        const qsizetype at = findSpecial(line, true);
        if (at < 0) {
            out.text += show(asShown(line)) + '\n';
            promptsBefore += static_cast<int>(line.count(marker));
            lineState_ = LineState::Start;
            start = nl + 1;
            continue;
        }
        // What stands before it stays visible: the prompt, or text of the design. A reply belongs to the
        // command whose prompt was the last one before it, so the prompts that are still ahead in this data
        // do not count.
        const QByteArray rest = line.mid(at);
        promptsBefore += static_cast<int>(line.count(marker));
        if (rest.startsWith(quiet)) {
            // Its prompt is on this line, or was shown before the command came: then the next one replaces
            // it.
            if (at == 0)
                ++hiddenPrompts_;
            const QByteArray lead = line.left(at > 0 ? at - 1 : 0);
            out.text += show(lead);
            advance(lead);
            start = nl + 1;
            continue;
        }
        const int prompt = promptsTotal_ - static_cast<int>(data.mid(start + at).count(marker));
        out.text += show(line.left(at));
        advance(line.left(at)); // the text goes on in the same line, the notice took its line end with it
        if (rest.startsWith(prefix)) {
            QStringList words;
            for (const std::string& w : lvd::wave::parseTclList(rest.mid(prefix.size()).toStdString()))
                words << QString::fromStdString(w);
            out.notices.push_back(words);
            out.noticePrompts.push_back(prompt);
        } else {
            JsonLine r;
            r.text = decodeToolText(rest);
            r.prompt = prompt;
            r.textOffset = out.text.size();
            out.replies.push_back(std::move(r));
        }
        start = nl + 1;
    }

    // An unfinished line. The shell's prompt never ends in a newline, so it must be shown at once;
    // only a part that could still become a notice or a reply is held back.
    QByteArray tail = data.mid(start);
    if (const qsizetype at = findSpecial(tail, false); at >= 0) {
        // Held back in front of what is already pending (half a prompt or a CR): losing half a prompt would
        // leave the session busy for ever.
        pending_ = tail.mid(at) + pending_;
        tail.truncate(at);
    } else if (const qsizetype after = tail.lastIndexOf(marker) + 1;
               after < tail.size() && (after > 0 || lineState_ != LineState::Text)) {
        // The beginning of a repeated command that is shown in another form.
        const auto echo = echoes_.constFind(promptsBefore + static_cast<int>(tail.count(marker)) - 1);
        if (echo != echoes_.constEnd() && echo->sent.startsWith(tail.mid(after))) {
            pending_ = tail.mid(after) + pending_;
            tail.truncate(after);
        }
    }
    out.text += show(tail);
    advance(tail);
    return out;
}

} // namespace lvd::gui
