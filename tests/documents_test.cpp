/* ZX-02: PDF documents (core/server/documents.h). The reader's protocol, expand_document with a
 * reader that serves made-up pages, and -- when RAD_TEST_PDF_READER names rad-pdf.exe and
 * RAD_TEST_PDF_FIXTURES the directory Projektmappe/Coder/scripts/pdf_fixtures.py writes -- the
 * real reader through its sandbox (job, low-integrity restricted token, three pipes). */
#include "rad_test.h"
#include "server/documents.h"
#include "mm/media.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

using namespace rad;
using namespace rad::server;

namespace {

void put_u32(std::vector<uint8_t>* b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b->push_back((uint8_t)(v >> (8 * i)));
}

/* One reader stream: `n` pages, each its text and a w x h grey picture. */
std::vector<uint8_t> stream_of(const std::vector<std::string>& texts, uint32_t w, uint32_t h) {
    std::vector<uint8_t> b = { 'R', 'A', 'D', 'P', 'D', 'F', '1', '\n' };
    put_u32(&b, (uint32_t)texts.size());
    for (const std::string& t : texts) {
        put_u32(&b, (uint32_t)t.size());
        b.insert(b.end(), t.begin(), t.end());
        put_u32(&b, w);
        put_u32(&b, h);
        b.insert(b.end(), (size_t)w * h * 3, 0x80);
    }
    return b;
}

/* A reader that serves the pages it was given, and counts its runs. */
class FakeReader : public DocReader {
public:
    explicit FakeReader(DocOptions o) : DocReader(std::move(o)) {}
    std::vector<std::string> pages = { "page one text", "" };
    int calls = 0;
    int64_t last_pixels = -1;

protected:
    int run(const std::vector<uint8_t>&, int64_t page_pixels, int64_t max_pages, DocPages* out,
            DocError* e, int64_t* n_pages, std::string* why) override {
        ++calls;
        last_pixels = page_pixels;
        if ((int64_t)pages.size() > max_pages) {
            *e = DocError::TooManyPages;
            *n_pages = (int64_t)pages.size();
            *why = "pages " + std::to_string(pages.size());
            return RAD_E_INVAL;
        }
        DocPageStream ps;
        ps.page_pixels = page_pixels;
        ps.out = out;
        ps.buf = page_pixels > 0 ? stream_of(pages, 4, 4) : stream_of(pages, 0, 0);
        if (!ps.take()) { *e = DocError::Internal; *why = ps.why; return RAD_E_IO; }
        return RAD_OK;
    }
};

const char* kPdfB64 = "JVBERi0xLjcKJSVFT0YK";   // "%PDF-1.7\n%%EOF\n"

json chat_file(const std::string& name, const std::string& data) {
    return json{ { "type", "file" }, { "file", { { "filename", name }, { "file_data", data } } } };
}

std::vector<uint8_t> slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

}  // namespace

TEST(the_reader_stream_becomes_pages_with_pngs) {
    DocPages pages;
    DocPageStream ps;
    ps.page_pixels = 64;
    ps.out = &pages;
    const std::vector<uint8_t> all = stream_of({ "a", "bc" }, 4, 4);
    /* Fed a byte at a time, as a pipe may deliver it. */
    for (uint8_t c : all) {
        ps.buf.push_back(c);
        CHECK(ps.take());
    }
    CHECK_EQ(pages.size(), (size_t)2);
    CHECK_EQ(pages[1].text, std::string("bc"));
    CHECK_EQ(pages[0].w, 4);
    CHECK(pages[0].png.size() > 8);
    CHECK(pages[0].png[1] == 'P' && pages[0].png[2] == 'N' && pages[0].png[3] == 'G');
}

TEST(a_reader_stream_that_breaks_its_protocol_is_a_fault) {
    DocPages pages;
    DocPageStream bad;
    bad.out = &pages;
    bad.buf = { 'X', 'A', 'D', 'P', 'D', 'F', '1', '\n', 1, 0, 0, 0 };
    CHECK(!bad.take());
    /* A picture larger than the bound asked for. */
    DocPageStream big;
    big.page_pixels = 4;
    big.out = &pages;
    big.buf = stream_of({ "x" }, 100, 100);
    CHECK(!big.take());
    /* A picture when none was asked for. */
    DocPageStream none;
    none.page_pixels = 0;
    none.out = &pages;
    none.buf = stream_of({ "x" }, 2, 2);
    CHECK(!none.take());
}

TEST(a_pdf_part_becomes_a_header_picture_and_text_per_page) {
    DocOptions o;
    o.enabled = true;
    FakeReader r(o);
    int64_t left = o.max_pages;
    int n_docs = 0;
    json parts = json::array();
    std::vector<std::pair<MediaKind, std::vector<uint8_t>>> media;
    ApiError e;
    CHECK_OK(expand_document(chat_file("r.pdf", kPdfB64), "file", "m", &r, true, &left, &n_docs,
                             &parts, &media, &e));
    /* page 1: header, marker, text; page 2 (no text): header, marker, placeholder. */
    CHECK_EQ(parts.size(), (size_t)6);
    CHECK_EQ(parts[0]["text"].get<std::string>(), std::string("--- r.pdf, page 1 of 2 ---\n"));
    CHECK_EQ(parts[1]["type"].get<std::string>(), std::string("media_marker"));
    CHECK_EQ(parts[2]["text"].get<std::string>(), std::string("page one text"));
    CHECK_EQ(parts[5]["text"].get<std::string>(), std::string("(no text on this page)"));
    CHECK_EQ(media.size(), (size_t)2);
    CHECK_EQ(left, o.max_pages - 2);
    CHECK_EQ(r.last_pixels, (int64_t)o.page_tokens * o.token_pixels);
    /* The next turn sends it again: answered from the cache. */
    CHECK_OK(expand_document(chat_file("r.pdf", kPdfB64), "file", "m", &r, true, &left, &n_docs,
                             &parts, &media, &e));
    CHECK_EQ(r.calls, 1);
    CHECK_EQ(r.hits(), (int64_t)1);
}

TEST(without_pictures_a_pdf_is_its_pages_text) {
    DocOptions o;
    o.enabled = true;
    FakeReader r(o);
    int64_t left = o.max_pages;
    int n_docs = 0;
    json parts = json::array();
    std::vector<std::pair<MediaKind, std::vector<uint8_t>>> media;
    ApiError e;
    /* A model without vision; the Responses form, unnamed. */
    const json part = json{ { "type", "input_file" }, { "file_data", kPdfB64 } };
    CHECK_OK(expand_document(part, "input_file", "m", &r, false, &left, &n_docs, &parts, &media, &e));
    CHECK_EQ(media.size(), (size_t)0);
    CHECK_EQ(r.last_pixels, (int64_t)0);
    CHECK_EQ(parts.size(), (size_t)2);
    CHECK_EQ(parts[0]["text"].get<std::string>(),
             std::string("--- document 1, page 1 of 2 ---\npage one text"));
}

TEST(a_request_has_a_page_budget_across_its_documents) {
    DocOptions o;
    o.enabled = true;
    o.max_pages = 3;
    FakeReader r(o);
    int64_t left = o.max_pages;
    int n_docs = 0;
    json parts = json::array();
    std::vector<std::pair<MediaKind, std::vector<uint8_t>>> media;
    ApiError e;
    CHECK_OK(expand_document(chat_file("a.pdf", kPdfB64), "file", "m", &r, true, &left, &n_docs,
                             &parts, &media, &e));
    CHECK_EQ(left, (int64_t)1);
    r.pages = { "x", "y" };   /* a different document of 2 pages: over what is left */
    CHECK_EQ(expand_document(chat_file("b.pdf", "JVBERi0xLjcKJSUK"), "file", "m", &r, true, &left,
                             &n_docs, &parts, &media, &e),
             RAD_E_INVAL);
    CHECK(e.message.find("earlier files took 2") != std::string::npos);
}

TEST(file_parts_that_are_not_pdfs_or_text_fail_with_their_field) {
    DocOptions o;
    o.enabled = true;
    o.max_bytes = 16;
    FakeReader r(o);
    int64_t left = o.max_pages;
    int n_docs = 0;
    json parts = json::array();
    std::vector<std::pair<MediaKind, std::vector<uint8_t>>> media;
    ApiError e;
    /* A text file goes the NX-12 way. */
    CHECK_OK(expand_document(chat_file("n.txt", "aGVsbG8K"), "file", "m", &r, true, &left, &n_docs,
                             &parts, &media, &e));
    CHECK_EQ(parts.back()["text"].get<std::string>(), std::string("--- n.txt ---\nhello\n"));
    /* Binary that is not a PDF. */
    CHECK_EQ(expand_document(chat_file("x.bin", "//79/A=="), "file", "m", &r, true, &left, &n_docs,
                             &parts, &media, &e),
             RAD_E_UNSUPPORTED);
    CHECK(e.message.find("reads PDFs and UTF-8 text files") != std::string::npos);
    CHECK(e.message.find("no PDF reader") == std::string::npos);
    /* No Files API, no fetching. */
    json fid = json{ { "type", "file" }, { "file", { { "file_id", "file-1" } } } };
    CHECK_EQ(expand_document(fid, "file", "m", &r, true, &left, &n_docs, &parts, &media, &e),
             RAD_E_UNSUPPORTED);
    CHECK_EQ(e.param, std::string("m.file.file_id"));
    json url = json{ { "type", "input_file" }, { "file_url", "https://example.invalid/a.pdf" } };
    CHECK_EQ(expand_document(url, "input_file", "m", &r, true, &left, &n_docs, &parts, &media, &e),
             RAD_E_UNSUPPORTED);
    /* Over the size bound, refused before decoding. */
    CHECK_EQ(expand_document(chat_file("big.pdf", std::string(64, 'A')), "file", "m", &r, true,
                             &left, &n_docs, &parts, &media, &e),
             RAD_E_INVAL);
    /* A bad detail. */
    json det = chat_file("r.pdf", kPdfB64);
    det["detail"] = "ultra";
    CHECK_EQ(expand_document(det, "file", "m", &r, true, &left, &n_docs, &parts, &media, &e),
             RAD_E_INVAL);
    CHECK_EQ(r.calls, 0);
}

TEST(no_reader_refuses_pdfs_with_501) {
    DocOptions o;
    o.enabled = true;
    o.reader = "J:/nonexistent/rad-pdf.exe";
    DocReader r(o);
    CHECK(!r.available());
    int64_t left = o.max_pages;
    int n_docs = 0;
    json parts = json::array();
    std::vector<std::pair<MediaKind, std::vector<uint8_t>>> media;
    ApiError e;
    CHECK_EQ(expand_document(chat_file("r.pdf", kPdfB64), "file", "m", &r, true, &left, &n_docs,
                             &parts, &media, &e),
             RAD_E_UNSUPPORTED);
    CHECK_EQ(e.status, 501);
}

/* The real reader, through its sandbox. */
TEST(the_sandboxed_reader_reads_text_scans_and_refuses_broken_files) {
    const char* exe = std::getenv("RAD_TEST_PDF_READER");
    const char* dir = std::getenv("RAD_TEST_PDF_FIXTURES");
    if (!exe || !dir) SKIP("RAD_TEST_PDF_READER / RAD_TEST_PDF_FIXTURES not set");
    DocOptions o;
    o.enabled = true;
    o.reader = exe;
    o.timeout_s = 30;
    o.cache_bytes = 0;
    DocReader r(o);
    CHECK(r.available());
    const std::string d = dir;
    std::shared_ptr<const DocPages> pages;
    DocError de = DocError::None;
    int64_t n = 0;
    std::string why;

    const int rc_text = r.read(slurp(d + "/text.pdf"), 1 << 20, 100, &pages, &de, &n, &why);
    if (rc_text != RAD_OK) std::fprintf(stderr, "    reader: %s (error %d)\n", why.c_str(), (int)de);
    CHECK_OK(rc_text);
    if (!pages) return;
    CHECK_EQ(pages->size(), (size_t)2);
    CHECK((*pages)[0].text.find("AMBER-FALCON-42") != std::string::npos);
    CHECK((*pages)[1].text.find("Total errors: 56") != std::string::npos);
    CHECK(!(*pages)[0].png.empty());

    /* A scan: no text layer, only its picture. */
    CHECK_OK(r.read(slurp(d + "/scanned.pdf"), 1 << 20, 100, &pages, &de, &n, &why));
    CHECK_EQ(pages->size(), (size_t)1);
    CHECK((*pages)[0].text.empty());
    CHECK((*pages)[0].w * (*pages)[0].h <= (1 << 20));
    CHECK(!(*pages)[0].png.empty());

    CHECK_EQ(r.read(slurp(d + "/broken.pdf"), 0, 100, &pages, &de, &n, &why), RAD_E_INVAL);
    CHECK(de == DocError::Format);
    CHECK_EQ(r.read(slurp(d + "/truncated.pdf"), 0, 100, &pages, &de, &n, &why), RAD_E_INVAL);
    CHECK(de == DocError::Format);
    CHECK_EQ(r.read(slurp(d + "/pages150.pdf"), 0, 100, &pages, &de, &n, &why), RAD_E_INVAL);
    CHECK(de == DocError::TooManyPages);
    CHECK_EQ(n, (int64_t)150);

    /* A decompression bomb under a tight memory bound: read or refused, never the server's
     * problem and never an internal fault. */
    DocOptions tight = o;
    tight.reader_mem_mib = 256;
    DocReader rt(tight);
    const int rc = rt.read(slurp(d + "/bigimage.pdf"), 4 << 20, 100, &pages, &de, &n, &why);
    CHECK(rc == RAD_OK || de == DocError::Crashed || de == DocError::Timeout);
    CHECK(de != DocError::Internal);
    CHECK_EQ(r.runs() + rt.runs(), (int64_t)6);
}

RAD_TEST_MAIN()
