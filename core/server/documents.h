/* documents.h -- PDF files in a chat message, read into the parts a model takes (ZX-02, Radiance
 * #971 ported to Windows).
 *
 * The providers' PDF input, as Claude and OpenAI describe theirs: each page becomes a picture of
 * the page and the page's extracted text, so a model that reads pictures sees layout, tables,
 * charts and scans, and every model gets the text. A document part is lowered, before the chat
 * template, into ordinary parts:
 *
 *   --- report.pdf, page 3 of 12 ---\n      a text part
 *   <the page's picture>                     a media_marker part, its PNG in the request's media
 *   <the page's text>                        a text part
 *
 * so the processor, the vision encoder (the sidecar) and the prefix cache take the pages as they
 * take any uploaded picture. A scanned page has no text layer: its picture alone carries it, and
 * the vision model reads it. `--document-layers text`, or a model without vision, gets each page's
 * header and text alone. A text file is read as NX-12 reads one (lower_text_document).
 *
 * The PDF itself is read by rad-pdf.exe, a process of its own a document (DocReader::run): PDF
 * parsers are the classic memory-safety hazard and pdfium is not thread-safe, so a hostile or
 * broken file fails its own request and nothing else. On Windows the reader runs
 *   - in a job object: one process, a memory and a CPU-time bound, killed with the job;
 *   - on a restricted token at low integrity, with no privileges, no environment but SystemRoot,
 *     no handles but its three pipes, no child processes and no dynamic code;
 *   - under a wall-clock bound, past which the job is terminated.
 * It reads the PDF from stdin and writes pages to stdout; it opens no file and no socket.
 * Reads are cached by content (DocReader::read), since a chat client sends the whole
 * conversation, PDF included, every turn; a hit needs the same bytes, so it reveals nothing.
 */
#pragma once
#include "iface.h"
#include "oai.h"

#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace rad {
namespace server {

struct DocOptions {
    bool enabled = false;
    /* What a page becomes: its picture and its text, the picture alone, or the text alone. */
    enum class Layers { Both, Image, Text } layers = Layers::Both;
    /* The order of a page's text: line by line down the page (columns of prose one at a time), or
     * as the page draws it. */
    enum class TextOrder { Stream, Layout } text_order = TextOrder::Layout;
    int64_t max_pages = 100;               /* a request's documents together */
    int64_t max_bytes = 50ll << 20;        /* one decoded file */
    int32_t page_tokens = 1568;            /* the picture budget `detail: auto` gives a page */
    int32_t timeout_s = 60;                /* one document, wall clock and CPU, then it is killed */
    int64_t cache_bytes = 512ll << 20;     /* read documents kept for the next turn; 0 off */
    int64_t reader_mem_mib = 2048;         /* the reader's committed-memory bound */
    /* The vision processor's sizing, set by the engine: sides step by `step` pixels, a token
     * covers `token_pixels`, a picture is sized into [min_pixels, max_pixels] (0: no bound). */
    int32_t step = 28;
    int64_t token_pixels = 784;
    int64_t min_pixels = 0, max_pixels = 0;
    std::string reader;                    /* rad-pdf; empty: beside the running executable */
};

struct DocPage {
    std::string text;
    int32_t w = 0, h = 0;                  /* 0 when the page was read without a picture */
    std::vector<uint8_t> png;
};
using DocPages = std::vector<DocPage>;

enum class DocError { None, NoReader, Password, Security, Format, TooManyPages, Page, Timeout,
                      Crashed, Internal };

class DocReader {
public:
    explicit DocReader(DocOptions o);
    virtual ~DocReader() = default;
    const DocOptions& options() const { return o_; }
    /* Whether a reader was found; without one every PDF fails with DocError::NoReader. */
    bool available() const { return !path_.empty(); }
    const std::string& reader_path() const { return path_; }

    /* A PDF's pages: their text, and with `page_pixels` > 0 a picture of each, at most that many
     * pixels. More than `max_pages` pages is DocError::TooManyPages with `*n_pages` set. A read is
     * kept by content, so the next turn's identical file costs a hash and a compare. */
    int read(const std::vector<uint8_t>& pdf, int64_t page_pixels, int64_t max_pages,
             std::shared_ptr<const DocPages>* out, DocError* e, int64_t* n_pages, std::string* why);

    /* Reads that ran the reader, and reads the cache answered: for the tests and /metrics. */
    int64_t runs() const;
    int64_t hits() const;

protected:
    /* Runs rad-pdf on `pdf`. A test replaces it. */
    virtual int run(const std::vector<uint8_t>& pdf, int64_t page_pixels, int64_t max_pages,
                    DocPages* out, DocError* e, int64_t* n_pages, std::string* why);

private:
    struct Entry {
        size_t hash = 0;
        int64_t page_pixels = 0;
        std::vector<uint8_t> pdf;          /* compared on a hit: the hash only finds candidates */
        std::shared_ptr<const DocPages> pages;
        size_t bytes = 0;
    };
    DocOptions o_;
    std::string path_;
    mutable std::mutex mu_;
    std::list<Entry> lru_;                 /* most recent first */
    size_t cached_ = 0;
    int64_t runs_ = 0, hits_ = 0;
};

/* The reader's stdout protocol, parsed a page at a time (rad-pdf.cpp writes it): exposed so a test
 * can feed it bytes. Each complete page's RGB becomes a PNG as soon as it arrives. */
struct DocPageStream {
    int64_t page_pixels = 0;
    std::vector<uint8_t> buf;
    size_t off = 0;
    bool head = false;
    uint32_t n = 0;
    DocPages* out = nullptr;
    std::string why;   /* a protocol fault: the reader is ours, so this is a bug, not input */
    /* Consumes every complete record in `buf`. False on a protocol fault. */
    bool take();
};

/* Whether decoded file bytes are a PDF: its header may follow up to 1 KB of junk, as readers
 * allow. */
bool looks_like_pdf(const std::vector<uint8_t>& b);

/* One document part ("file" or "input_file") as chat parts appended to `parts`, its pages'
 * pictures to `media` in the order of their markers. A text file goes through
 * lower_text_document. `pictures` is whether the model takes pictures here; `*pages_left` counts
 * down across a request's documents; `*n_docs` numbers unnamed ones. `field` prefixes the error's
 * field name. */
int expand_document(const json& part, const std::string& type, const std::string& field,
                    DocReader* r, bool pictures, int64_t* pages_left, int* n_docs, json* parts,
                    std::vector<std::pair<MediaKind, std::vector<uint8_t>>>* media, ApiError* err);

}  // namespace server
}  // namespace rad
