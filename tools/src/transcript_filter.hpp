// SPDX-License-Identifier: GPL-3.0-or-later
// What the command compatibility layer and the program that started the simulator tell each other: the keys
// in the environment and the requests in the simulator's output.
#pragma once

#include <fstream>
#include <functional>
#include <string>
#include <utility>

namespace lvd::tools {

/// The keys of one simulator process. Lines that ask for something carry one, so that text the design prints
/// is never taken for a request.
struct SessionKeys {
    std::string output; ///< in the requests in the simulator's output
    std::string link;   ///< from which a script makes the keys of the designs it loads
    /// LVDSIM_KEY, which the layer reads and removes: other users cannot see the environment of a process
    /// (they can see its command line).
    std::pair<std::string, std::string> environment() const { return {"LVDSIM_KEY", output + " " + link}; }
};
SessionKeys newSessionKeys();

/// Passes the output of a simulator on, except for the requests `@@lvd<key> transcript file <name>`: from
/// there on the output also goes to that file (with plain line ends), an empty name ends it.
class TranscriptFilter {
public:
    using Sink = std::function<void(const std::string&)>;
    /// `show` gets the text, `problem` the message when a file cannot be written.
    TranscriptFilter(const std::string& outputKey, Sink show, Sink problem);

    void feed(const std::string& text);
    /// The output is at its end: shows what was held back because it could have become a request.
    void finish();

private:
    void pass(const std::string& text);
    void chooseFile(const std::string& name);

    std::string request_;
    Sink show_, problem_;
    std::ofstream file_;
    std::string pending_;
};

} // namespace lvd::tools
