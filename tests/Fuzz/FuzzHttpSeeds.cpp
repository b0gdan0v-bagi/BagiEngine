#include <Fuzz/FuzzHttpResponseInput.h>
#include <Fuzz/FuzzSeeds.h>

namespace BECore::Fuzz {

    namespace {

        constexpr const char* kHttpResponseFolder = "http_response";

        constexpr size_t kLimitIndexOf65536 = 5;
        constexpr size_t kLimitIndexOf16 = 2;
        constexpr uint8_t kPieceOf7 = 6;

        void Add(Vector<FuzzSeedFile>& seeds, const char* name, size_t limitIndex, uint8_t piece, StringView answer) {
            seeds.push_back({kHttpResponseFolder, name, HttpResponseInput::Pack(limitIndex, piece, answer)});
        }

    }  // namespace

    void AddHttpResponseSeeds(Vector<FuzzSeedFile>& seeds) {
        Add(seeds, "plain.bin", kLimitIndexOf65536, 0, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nETag: \"v1\"\r\nContent-Length: 17\r\nConnection: close\r\n\r\n{\"entries\":[1,2]}");
        Add(seeds, "chunked.bin", kLimitIndexOf65536, kPieceOf7, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;ext=1\r\nhello\r\nB\r\n, chunked!!\r\n0\r\nX-Trailer: 1\r\n\r\n");
        Add(seeds, "not-modified.bin", kLimitIndexOf65536, 0, "HTTP/1.1 304 Not Modified\r\nETag: \"v1\"\r\nContent-Length: 17\r\n\r\n");
        Add(seeds, "refusal.bin", kLimitIndexOf65536, 0, "HTTP/1.1 422 Unprocessable Entity\r\nContent-Type: application/json\r\nContent-Length: 27\r\n\r\n{\"detail\":\"unknown tag: x\"}");
        Add(seeds, "until-close.bin", kLimitIndexOf65536, 0, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nthe body ends with the stream");
        Add(seeds, "interim.bin", kLimitIndexOf65536, kPieceOf7, "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
        Add(seeds, "redirect.bin", kLimitIndexOf65536, 0, "HTTP/1.1 302 Found\r\nLocation: http://other.example/\r\nContent-Length: 0\r\n\r\n");
        Add(seeds, "encoded.bin", kLimitIndexOf65536, 0, "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: 2\r\n\r\nxx");
        Add(seeds, "over-the-limit.bin", kLimitIndexOf16, 0, "HTTP/1.1 200 OK\r\nContent-Length: 17\r\n\r\n{\"entries\":[1,2]}");
        Add(seeds, "chunk-size-overflow.bin", kLimitIndexOf65536, 0, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFFFFFFFFFFFFFF\r\n");
        Add(seeds, "length-conflict.bin", kLimitIndexOf65536, 0, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\nabc");
        Add(seeds, "bad-head.bin", kLimitIndexOf65536, 0, "HTTP/2 200\r\nFolded\r\n value\r\n\r\n");
    }

}  // namespace BECore::Fuzz
