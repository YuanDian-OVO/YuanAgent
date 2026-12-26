#include "agent_sse.inc"
#include <cstdio>
#include <cstdlib>
static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { std::printf("FAIL: %s\n", what); ++failures; } }
static std::vector<SseEvent> decode(const std::string& input, size_t step, bool expectFinish, const char* what) {
    SseDecoder d; bool ok = true;
    for (size_t i = 0; i < input.size() && ok; i += step) ok = d.feed(input.data() + i, std::min(step, input.size() - i));
    if (ok) ok = d.finish();
    check(ok == expectFinish, what);
    if (!ok && expectFinish) std::printf("decoder error: %s\n", d.error.c_str());
    std::vector<SseEvent> out; d.takeEvents(out); return out;
}
int main() {
    const std::string stream = std::string("\xef\xbb\xbf", 3) + ": hi\r\nevent: delta\r\ndata: a\r\ndata: 中文\r\nid: 7\r\n\r\ndata:\r\n\r\nretry: 5\r\ndata: last\r\n\r\n";
    for (size_t step = 1; step <= stream.size(); ++step) {
        std::vector<SseEvent> e = decode(stream, step, true, "every chunk size");
        check(e.size() == 3, "three events");
        if (e.size() != 3) continue;
        check(e[0].event == "delta", "event field");
        check(e[0].data == "a\n中文", "multiline UTF-8 data");
        check(e[0].id == "7", "id field");
        check(e[1].data.empty() && e[1].event == "message", "empty data event");
        check(e[2].data == "last", "last event");
    }
    decode("data: unfinished\n", 3, false, "missing blank terminator");
    decode("data: unfinished", 3, false, "missing terminator and newline");
    decode("data: bad\0x\n\n", 2, false, "NUL in data rejected");
    decode("data: bad\xe4\xb8\n\n", 2, false, "truncated UTF-8 rejected");
    decode("data: bad\xc0\xaf\n\n", 2, false, "overlong UTF-8 rejected");
    decode("data: bad\xed\xa0\x80\n\n", 2, false, "UTF-16 surrogate byte sequence rejected");
    std::vector<SseEvent> validUtf8 = decode("data: \xe4\xb8\xad\xf0\x9f\x98\x80\n\n", 1, true, "valid multibyte UTF-8");
    check(validUtf8.size() == 1 && validUtf8[0].data == "\xe4\xb8\xad\xf0\x9f\x98\x80", "UTF-8 content preserved");
    std::vector<SseEvent> ignoredId = decode(std::string("id: bad\0id\n", 11) + "retry: 9\ndata: ok\n\n", 3, true, "NUL in id ignored");
    check(ignoredId.size() == 1 && ignoredId[0].data == "ok" && ignoredId[0].id.empty(), "NUL id and retry have no effect");
    std::string hugeId(5000, 'i');
    std::vector<SseEvent> longId = decode("id: " + hugeId + "\ndata: ok\n\n", 4096, true, "oversize id ignored");
    check(longId.size() == 1 && longId[0].id.empty(), "id memory capped");
    {
        SseDecoder d;
        bool ok = d.feed("data: ok\n\n", 10) && d.finish();
        check(ok && !d.feed("data: late\n\n", 12), "feed after finish rejected");
    }
    {
        SseDecoder d;
        check(!d.feed("data: ok\n\n", 10) || d.finish(), "small prefix accepted");
        std::string flood(17000000, ':');
        check(!d.feed(flood.data(), flood.size()), "single oversized chunk rejected without underflow");
    }
    {
        SseDecoder d;
        std::string idLine = "id: " + std::string(4000, 'i') + "\n";
        check(d.feed(idLine.data(), idLine.size()), "large id accepted");
        bool rejected = false;
        for (int i = 0; i < 5000 && !rejected; ++i) rejected = !d.feed("data:\n\n", 7);
        check(rejected && !d.error.empty(), "queued event amplification capped");
    }
    {
        SseDecoder d;
        bool ok = true;
        for (int i = 0; i < 100001 && ok; ++i) ok = d.feed("data:\n\n", 7);
        check(!ok && d.events.size() == 100000, "event count capped before overflow event");
    }
    decode(std::string("\xef\xbb", 2), 1, false, "truncated BOM");
    decode("\xef\xbb\xbf\n", 1, true, "BOM only");
    std::vector<SseEvent> retry = decode("data: one\rdata: two\r\r", 1, true, "bare CR");
    check(retry.size() == 1 && retry[0].data == "one\ntwo", "bare CR line handling");
    std::vector<SseEvent> nosep = decode("data:a\ndata:b\n\n", 1, true, "multiline no separator");
    check(nosep.size() == 1 && nosep[0].data == "a\nb", "multiline no separator");
    decode("data: x\n\n\n\n", 1, true, "extra blank lines");
    std::string big(200000, 'x'); decode("data: " + big + "\n" + big + "\n\n", 4096, true, "large multiline event");
    std::printf("SSE tests: %s (%d failures)\n", failures ? "FAILED" : "PASS", failures);
    return failures ? 1 : 0;
}
