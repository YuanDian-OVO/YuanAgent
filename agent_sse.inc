// Incremental Server-Sent Events decoder. Arbitrary TCP chunks (including
// split UTF-8 bytes and split CRLF) are accepted without treating a transport
// chunk as an event boundary. Memory is bounded per line and per event.
#include <cstddef>
#include <string>
#include <vector>

struct SseEvent {
    std::string event;
    std::string data;
    std::string id;
};

class SseDecoder {
public:
    SseDecoder() : skipLf(false), bomChecked(false), hasData(false),
                   dataBytes(0), totalBytes(0), queuedBytes(0),
                   finished(false), failed(false) {}

    bool feed(const char* bytes, size_t count) {
        if (failed) return false;
        if (finished) { fail("SSE data arrived after end of stream"); return false; }
        size_t offset = 0;
        if (!bomChecked && count) {
            static const unsigned char bom[] = {0xef, 0xbb, 0xbf};
            size_t add = 3 - bomPrefix.size();
            if (add > count) add = count;
            bomPrefix.append(bytes, add);
            bool mismatch = false;
            for (size_t i = 0; i < bomPrefix.size(); ++i)
                if (static_cast<unsigned char>(bomPrefix[i]) != bom[i]) { mismatch = true; break; }
            if (!mismatch && bomPrefix.size() < 3) return true;
            bomChecked = true;
            offset = add;
            std::string prefix = bomPrefix;
            bomPrefix.clear();
            if (!mismatch && prefix.size() == 3) {
                // UTF-8 BOM consumed.
            } else if (!consume(prefix.data(), prefix.size())) return false;
        }
        if (bomChecked && count > MAX_TOTAL - totalBytes) {
            fail("SSE response exceeds safety limit"); return false;
        }
        if (!consume(bytes + offset, count - offset)) return false;
        return true;
    }

private:
    // consume is intentionally private: feed is the only incremental API.
    bool consume(const char* bytes, size_t count) {
        if (failed) return false;
        if (finished) { fail("SSE data arrived after end of stream"); return false; }
        if (count > MAX_TOTAL || totalBytes > MAX_TOTAL - count) {
            fail("SSE response exceeds safety limit"); return false;
        }
        totalBytes += count;
        for (size_t i = 0; i < count && !failed; ++i) {
            char c = bytes[i];
            if (skipLf) {
                skipLf = false;
                if (c == '\n') continue;
            }
            if (c == '\r') { endLine(); skipLf = true; continue; }
            if (c == '\n') { endLine(); continue; }
            if (line.size() >= MAX_LINE) { fail("SSE line exceeds safety limit"); break; }
            line += c;
        }
        return !failed;
    }

public:
    bool finish() {
        if (failed) return false;
        if (finished) return true;
        // A final unterminated line is not a complete SSE event. Treat it as
        // possible truncation rather than pretending the answer was complete.
        if (!bomChecked && bomPrefix.size() == 2 && static_cast<unsigned char>(bomPrefix[0]) == 0xef &&
            static_cast<unsigned char>(bomPrefix[1]) == 0xbb) {
            fail("truncated UTF-8 BOM in SSE stream");
            return false;
        }
        if (!bomChecked && !bomPrefix.empty()) {
            bomChecked = true;
            if (!consume(bomPrefix.data(), bomPrefix.size())) return false;
            bomPrefix.clear();
        }
        if (failed) return false;
        finished = true;
        if (!line.empty()) { fail("unterminated SSE line at end of stream"); return false; }
        if (hasData) { fail("unterminated SSE event at end of stream"); return false; }
        return true;
    }

    void takeEvents(std::vector<SseEvent>& out) {
        out.swap(events);
        events.clear();
        queuedBytes = 0;
    }

    std::string error;
    std::vector<SseEvent> events;
    static const size_t MAX_LINE = 2u * 1024u * 1024u;
    static const size_t MAX_EVENT = 2u * 1024u * 1024u;
    static const size_t MAX_TOTAL = 16u * 1024u * 1024u;
    static const size_t MAX_RETAINED = 16u * 1024u * 1024u;
    static const size_t MAX_ID = 4096u;
    static const size_t MAX_EVENTS = 100000u;

private:
    std::string line, bomPrefix, data, eventType, lastId;
    bool skipLf, bomChecked, hasData;
    size_t dataBytes, totalBytes, queuedBytes;
    bool finished, failed;

    void fail(const char* message) {
        if (!failed) error = message;
        failed = true;
    }

    static bool validUtf8(const std::string& text) {
        const unsigned char* p = reinterpret_cast<const unsigned char*>(text.data());
        size_t n = text.size();
        for (size_t i = 0; i < n;) {
            unsigned char c = p[i++];
            if (c < 0x80) continue;
            unsigned char lo = 0x80, hi = 0xbf;
            size_t need = 0;
            if (c >= 0xc2 && c <= 0xdf) need = 1;
            else if (c == 0xe0) { need = 2; lo = 0xa0; }
            else if (c >= 0xe1 && c <= 0xec) need = 2;
            else if (c == 0xed) { need = 2; hi = 0x9f; }
            else if (c == 0xee || c == 0xef) need = 2;
            else if (c == 0xf0) { need = 3; lo = 0x90; }
            else if (c == 0xf1 && c <= 0xf3) need = 3;
            else if (c == 0xf4) { need = 3; hi = 0x8f; }
            else return false;
            if (need > n - i || p[i] < lo || p[i] > hi) return false;
            ++i;
            for (size_t j = 1; j < need; ++j, ++i)
                if ((p[i] & 0xc0) != 0x80) return false;
        }
        return true;
    }

    void endLine() {
        if (line.empty()) {
            if (hasData) {
                if (events.size() >= MAX_EVENTS) { fail("too many SSE events without being consumed"); return; }
                std::string name = eventType.empty() ? "message" : eventType;
                size_t add = data.size() + lastId.size() + name.size();
                if (add > MAX_RETAINED || queuedBytes > MAX_RETAINED - add) {
                    fail("queued SSE events exceed safety limit"); return;
                }
                events.push_back(SseEvent{name, data, lastId});
                queuedBytes += add;
            }
            data.clear(); eventType.clear(); hasData = false; dataBytes = 0;
            return;
        }
        if (line.find('\0') != std::string::npos) {
            // Per SSE, an id field containing NUL is ignored. NUL is not a
            // valid character in data or other UTF-8 fields for this client.
            if (line.compare(0, 2, "id") == 0 &&
                (line.size() == 2 || line[2] == ':')) { line.clear(); return; }
            fail("NUL or invalid UTF-8 in SSE stream"); return;
        }
        if (!validUtf8(line)) { fail("NUL or invalid UTF-8 in SSE stream"); return; }
        std::string field = line, value;
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            field = line.substr(0, colon);
            value = line.substr(colon + 1);
            if (!value.empty() && value[0] == ' ') value.erase(0, 1);
        }
        line.clear();
        if (field.empty() || field[0] == ':') return;
        if (field == "data") {
            if (dataBytes + value.size() + (hasData ? 1 : 0) > MAX_EVENT) {
                fail("SSE event exceeds safety limit"); return;
            }
            if (hasData) { data += '\n'; ++dataBytes; }
            data += value; dataBytes += value.size(); hasData = true;
        } else if (field == "event") {
            eventType = value;
        } else if (field == "id") {
            if (value.size() <= MAX_ID) lastId = value;
        }
        // retry and extension fields have no effect on this client.
    }
};
