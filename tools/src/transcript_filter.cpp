// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcript_filter.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string_view>

namespace lvd::tools {

SessionKeys newSessionKeys() {
    std::random_device source; // the generator of the operating system
    const auto key = [&source] {
        std::string out;
        for (int i = 0; i < 4; ++i) {
            char word[9];
            std::snprintf(word, sizeof word, "%08x", static_cast<unsigned>(source()));
            out += word;
        }
        return out;
    };
    return {key(), key()};
}

TranscriptFilter::TranscriptFilter(const std::string& outputKey, Sink show, Sink problem)
    : request_("@@lvd" + outputKey + " transcript file ")
    , show_(std::move(show))
    , problem_(std::move(problem)) {}

void TranscriptFilter::feed(const std::string& text) {
    pending_ += text;
    // Anywhere, not only at the start of a line: the design may have written a part of one before.
    for (std::size_t at = pending_.find(request_); at != std::string::npos; at = pending_.find(request_)) {
        pass(pending_.substr(0, at));
        pending_.erase(0, at);
        const std::size_t nl = pending_.find('\n');
        if (nl == std::string::npos)
            return;
        std::string name = pending_.substr(request_.size(), nl - request_.size());
        pending_.erase(0, nl + 1);
        std::erase(name, '\r');
        chooseFile(name);
    }
    // The end is held back while it can still become a request.
    std::size_t keep = std::min(pending_.size(), request_.size());
    while (keep > 0 &&
           !std::string_view(request_).starts_with(std::string_view(pending_).substr(pending_.size() - keep)))
        --keep;
    pass(pending_.substr(0, pending_.size() - keep));
    pending_.erase(0, pending_.size() - keep);
}

void TranscriptFilter::finish() {
    pass(pending_);
    pending_.clear();
}

void TranscriptFilter::pass(const std::string& text) {
    if (text.empty())
        return;
    show_(text);
    if (!file_.is_open())
        return;
    std::string plain = text;
    std::erase(plain, '\r');
    file_ << plain << std::flush;
}

void TranscriptFilter::chooseFile(const std::string& name) {
    if (file_.is_open())
        file_.close();
    file_.clear();
    if (name.empty())
        return;
    file_.open(std::filesystem::path(name), std::ios::binary | std::ios::trunc);
    if (!file_.is_open())
        problem_("** Warning: (lvdsim) transcript file: cannot write '" + name + "'\n");
}

} // namespace lvd::tools
