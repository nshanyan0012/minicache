#include "Trace.h"

#include <zlib.h>

#include <cctype>
#include <stdexcept>

namespace {

[[noreturn]] void parseError(const std::string& path, std::size_t lineNo, const std::string& line) {
    throw std::runtime_error(path + ":" + std::to_string(lineNo) + ": cannot parse line: '" + line + "'");
}

// Parses a hex number (optional 0x) starting at `pos`; moves `pos` after it.
bool parseHex(const std::string& s, std::size_t& pos, std::uint64_t& value) {
    if (pos + 1 < s.size() && s[pos] == '0' && (s[pos + 1] == 'x' || s[pos + 1] == 'X')) {
        pos += 2;
    }
    const std::size_t start = pos;
    value = 0;
    while (pos < s.size() && std::isxdigit(static_cast<unsigned char>(s[pos]))) {
        const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(s[pos])));
        value = value * 16 + static_cast<std::uint64_t>(c <= '9' ? c - '0' : c - 'a' + 10);
        ++pos;
    }
    return pos > start;
}

bool parseDec(const std::string& s, std::size_t& pos, std::uint32_t& value) {
    const std::size_t start = pos;
    value = 0;
    while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
        value = value * 10 + static_cast<std::uint32_t>(s[pos] - '0');
        ++pos;
    }
    return pos > start;
}

void skipSpaces(const std::string& s, std::size_t& pos) {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) {
        ++pos;
    }
}

// Reads text lines from a plain or gzip-compressed file (zlib handles both).
class LineReader {
public:
    explicit LineReader(const std::string& path) : file_(gzopen(path.c_str(), "rb")) {
        if (file_ == nullptr) {
            throw std::runtime_error("cannot open trace file: " + path);
        }
        gzbuffer(file_, 1 << 20);
    }
    ~LineReader() { gzclose(file_); }
    LineReader(const LineReader&) = delete;
    LineReader& operator=(const LineReader&) = delete;

    bool next(std::string& line) {
        line.clear();
        char buf[512];
        while (gzgets(file_, buf, sizeof buf) != nullptr) {
            line += buf;
            if (!line.empty() && line.back() == '\n') {
                line.pop_back();
                return true;
            }
        }
        int err = 0;
        gzerror(file_, &err);
        if (err != Z_OK && err != Z_STREAM_END) {
            throw std::runtime_error("error while reading compressed trace");
        }
        return !line.empty();  // last line without a newline
    }

private:
    gzFile file_;
};

}  // namespace

Trace loadTrace(const std::string& path, bool includeInstructions) {
    LineReader in(path);

    Trace trace;
    std::string line;
    std::size_t lineNo = 0;

    while (in.next(line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();  // Windows line endings
        }
        ++lineNo;
        std::size_t pos = 0;
        skipSpaces(line, pos);
        if (pos == line.size() || line[pos] == '#' || line.compare(pos, 2, "==") == 0) {
            continue;
        }

        char kind = 'L';
        const char first = static_cast<char>(std::toupper(static_cast<unsigned char>(line[pos])));
        const bool hasKind = pos + 1 < line.size() && std::isspace(static_cast<unsigned char>(line[pos + 1]));
        if (hasKind) {
            switch (first) {
                case 'I': kind = 'I'; break;
                case 'L': case 'R': kind = 'L'; break;
                case 'S': case 'W': kind = 'S'; break;
                case 'M': kind = 'M'; break;
                default: parseError(path, lineNo, line);
            }
            ++pos;
            skipSpaces(line, pos);
        }

        MemAccess a{0, 1, kind};
        if (!parseHex(line, pos, a.addr)) {
            parseError(path, lineNo, line);
        }
        if (pos < line.size() && line[pos] == ',') {
            ++pos;
            if (!parseDec(line, pos, a.size) || a.size == 0) {
                parseError(path, lineNo, line);
            }
        }
        skipSpaces(line, pos);
        if (pos != line.size()) {
            parseError(path, lineNo, line);
        }

        if (kind == 'I') {
            ++trace.instructions;
            if (!includeInstructions) {
                continue;
            }
        }
        trace.accesses.push_back(a);
    }
    return trace;
}

std::vector<std::uint64_t> lineAddresses(const Trace& trace, std::size_t lineSize) {
    std::vector<std::uint64_t> out;
    out.reserve(trace.accesses.size());
    const std::uint64_t mask = ~static_cast<std::uint64_t>(lineSize - 1);
    for (const MemAccess& a : trace.accesses) {
        const std::uint64_t first = a.addr & mask;
        const std::uint64_t last = (a.addr + a.size - 1) & mask;
        for (std::uint64_t l = first; l <= last; l += lineSize) {
            out.push_back(l);
        }
    }
    return out;
}
