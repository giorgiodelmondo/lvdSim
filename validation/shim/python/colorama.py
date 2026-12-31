# SPDX-License-Identifier: GPL-3.0-or-later
"""The part of the package with this name that VUnit uses: the text is written without colours."""
import re


class AnsiToWin32:
    def __init__(self, wrapped, **_):
        self.wrapped, self.stream = wrapped, self

    def write(self, text):
        return self.wrapped.write(re.sub(r"\x1b\[[0-9;]*m", "", text))

    def __getattr__(self, name):
        return getattr(self.wrapped, name)
